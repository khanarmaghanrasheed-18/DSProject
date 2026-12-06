# PaperTrail: Team Guide

CS2001 Data Structures, Fall 2026, final project.

| Member | Roll number | Part |
|---|---|---|
| Khan Armaghan Rasheed | i250532 | Part A: foundations, explorer, recycle bin, memory and testing tools |
| Muhammad Zaryaab | i250553 | Part B: document text, edits, version control and merge |
| Muhammad Abdul Wasay | i250937 | Part C: search, Bloom filters, blocklist, link and embed graphs, similarity |

**How to read this guide:**
- **Everyone** reads Sections 1 to 5. They explain what the program does, how to build and run it, and how the pieces fit together.
- **Then read only your own part** in Section 6. It lists the files and functions you own, what you must be able to explain, likely viva questions with short answers, and what to show in the demo.
- For the deeper "why this structure and not another" reasoning, see [DATA_STRUCTURES.md](DATA_STRUCTURES.md). For the decisions we made where the specification was silent, see [README.md](README.md).

---

## 1. What the project is

PaperTrail is a **terminal program** written in C++17. You type commands at a prompt and it prints results. It combines three tools:

1. **A file explorer.** You can:
   - make folders and text documents;
   - move between folders and list them;
   - star documents;
   - delete to a recycle bin and restore.
2. **A multi-author text editor.** Every line remembers who last wrote it.
3. **A small version-control system, like Git.** You can:
   - save versions (commits) and see the history;
   - view an old version;
   - copy a document into a branch (fork) and find where two branches split;
   - merge two branches, choosing keep or take when both changed the same line.

On top of these it has:
- word and prefix search;
- wiki-style links and embeds between documents, with link queries;
- a similarity checker;
- a blocked-word list;
- testing tools: an invariant checker, a fuzzer, a Bloom filter experiment and an allocation (leak) report.

**The main rule of the course:** every data structure is written by us. No STL containers (vector, map, list…), no STL algorithms (sort…), no smart pointers. Only `std::string`, `iostream` and `fstream` are used, plus `malloc`/`free` and `<new>` for the memory tracker, which the TA allowed.

Everything lives in memory while the program runs. Nothing is saved to disk except the fuzzer's command file.

---

## 2. Building and running

You need g++ (on Windows, from MSYS2).

```
g++ -std=c++17 -Wall -Wextra -O2 src/*.cpp -o papertrail
```

It must finish with no output at all; any output means a warning or error. Then run it one of two ways:

| Mode | Command | What happens |
|---|---|---|
| Interactive | `./papertrail` | You type commands at the prompt. `exit` quits. |
| Script | `./papertrail tests/t2_history.txt` | Commands are read from the file. Each is printed after the prompt as if typed, then the program exits by itself. |

Two details about script mode:
- **It never reads the keyboard.** If a merge asks keep/take, the answer is taken from the next line of the script. The portal requires this, because the TA grades by running scripts automatically.
- **It always ends with the allocation report**, for example `allocations: 82 made, 82 freed, 0 live`, which proves no memory leaked.

Unit tests of the hand-written structures are optional:
```
g++ -std=c++17 -Wall -Wextra -O2 tests/unit_tests.cpp src/bptree.cpp -o unit_tests
./unit_tests          # prints 39 passed, 0 failed
```

---

## 3. The ideas, explained once

Every part of the project builds on these. Learn the words in **bold**.

### 3.1 Three kinds of ID
| ID | Example | Names | Given |
|---|---|---|---|
| FileID | `F1` | a document | when the document is created |
| LineID | `L1` | one line of text | when the line is created; it never changes |
| CommitID | `c2` | one saved version | on save, document creation, fork or merge |

IDs are never reused.

### 3.2 Explorer
- **Folders and files form a tree.** `root` is the top folder.
- **The prompt is a breadcrumb:** `root > uni > notes.txt $` means you are in folder `uni` with `notes.txt` open.
- **Paths** are absolute (`/uni/notes.txt`) or relative (`notes.txt`, `../x.txt`).
- **One document is open at a time.** Editing commands act on it.

### 3.3 Lines and the LineID idea (the most important idea)
- **Every line has a permanent LineID.**
- **Line numbers shift** whenever a line is inserted or deleted above, and two branches soon disagree about what "line 3" is.
- So **changes are always recorded by LineID, never by line number**. Line numbers exist only for the user's display and commands.

### 3.4 Ops
Each edit creates an **op** (operation), a small record of exactly what changed:

| Op | Created by | Stores |
|---|---|---|
| InsertLine | `add`, `insert`, `embed` | new LineID, **anchor** (the LineID it was placed after), text, author |
| DeleteLine | `delete` | LineID, previous line's LineID, old text and author, who deleted |
| EditLine | `edit` | LineID, old and new text, old and new author |

- Because each op stores both before and after, it can be **undone** (its inverse).
- Because it uses LineIDs, it can be **replayed on another branch**.

### 3.5 Staging, save, discard
- An edit changes the text **immediately**, so `show` displays it.
- The op also waits in the document's **staging queue**.
- **`save`** turns the queue into one **commit**.
- **`discard`** undoes the queued ops, newest first.
- The search index, the link and embed graphs, and the commit's Bloom filter are updated **only on save**.

### 3.6 Commits and history
- **A commit stores its parent and the ops since the parent, not a copy of the text.** It also stores a tick (time), a depth and a Bloom filter.
- **Every command is one tick** of the clock (`t=14`).
- **The document's head** is its newest commit.
- **`log`** walks back through the first parents.
- **`view c2`** rebuilds that version by replaying ops from the root.

### 3.7 Fork and common ancestor
- **`fork a b`** makes a new document b whose head is a's head. The history is now a branching graph, a **DAG**.
- **`common a b`** finds the **lowest common ancestor (LCA)**, the newest commit both share, and lists what each side added since.

### 3.8 Merge
`merge b into a` brings b's changes into a.
1. Find the LCA.
2. Replay b's commits since the LCA onto a working copy of a.
3. Lines that a also changed since the LCA (the **touched set**) give **conflicts**. The user answers `keep` (a's version), `take` (b's version) or `abort` (nothing changes).
4. A successful merge makes a **merge commit with two parents**.

### 3.9 Recycle bin
- **`rm`** moves a document or a whole folder to the bin.
- **`restore n`** brings item n back.
- **`emptybin`** deletes permanently and frees the history. A commit is freed only when nothing uses it any more (**reference counting**).

### 3.10 Search
- **`search word`** finds lines containing the word. **`search pre*`** finds words starting with "pre".
- **It uses one global index:** word → list of (FileID, LineID).
- **Before an exact search**, each document's commit **Bloom filter** can say "definitely not here", which skips work.

### 3.11 Links and embeds
- **`[[todo.txt]]`** in a line is a **link**.
- **`{{embed:todo.txt}}`** is an **embed**: `show` prints todo.txt's lines inside this document.
- **Queries:**
  - `backlinks`: who links here;
  - `related h`: documents within h link steps;
  - `broken`: links to missing documents;
  - `orphans`: documents nothing links to.
- **Embed cycles** (A embeds B embeds A) are refused.

### 3.12 Similarity and blocklist
- **`similar k`** finds the k most similar document pairs, comparing **shingles** (groups of 3 consecutive words).
- **`block word`** bans a word. Lines containing it get warnings, and a **counting Bloom filter** makes these checks fast.

### 3.13 Testing tools
- **`check on`**: after every command, verifies that all structures are consistent.
- **`fuzz seed count`**: runs `count` random commands with checking on. The seed makes the run repeatable, and the commands are saved to `fuzz_<seed>.txt` for replay.
- **`fptest`**: measures a Bloom filter's false-positive rate against the formula.

---

## 4. Command reference

| Area | Commands |
|---|---|
| Explorer | `pwd` · `cd <path>` · `ls [name\|modified\|size\|ext] [asc\|desc]` · `mkdir <name>` · `new <name>` · `open <name>` · `star <name>` · `unstar <name>` · `props <name>` |
| Recycle bin | `rm <name>` · `bin` · `restore <n>` · `emptybin` |
| Editing | `as <author> add "text"` · `as <author> insert <n> "text"` · `as <author> edit <n> "text"` · `as <author> delete <n>` · `as <author> embed <name>` · `show` · `authors` |
| Versions | `save` · `discard` · `log` · `view <commit>` · `fork <doc> <new-name>` · `common <doc1> <doc2>` · `merge <incoming> into <current>` |
| Search and graphs | `search <word>` · `search <prefix>*` · `backlinks` · `related <h>` · `broken` · `orphans` |
| Similarity, blocklist | `similar <k> [percent]` · `block <word>` · `unblock <word>` · `blocked` · `fptest <bloom\|counting> <m> <k> <n>` |
| Tools | `check on\|off` · `fuzz <seed> <count>` · `run <file>` · `bporder <m>` · `exit` |

**Limits:** 50 documents, 5,000 lines per document, 200 characters per line.

---

## 5. How the code is organised

```
src/
  main.cpp            starts the tracker, runs interactive or script mode, prints the allocation report
  ds.h                foundations: dynamic array, ring queue, stack, hash map, min-heap, merge sort, hashes
  avl.h               order-statistic AVL tree of lines + LineID map (TextState)
  bptree.h/.cpp       B+ tree search index
  bloom.h             Bloom filter and counting Bloom filter
  graph.h             link/embed graph (adjacency lists, BFS/DFS helpers)
  tracker.h/.cpp      allocation tracker (operator new/delete overrides)
  engine.h            the Engine class: all state, structs Op/Commit/Node/Doc, constants
  engine_core.cpp     command dispatch, paths, commits, ops, derived updates, the "as" command
  engine_cmds.cpp     most commands: explorer, bin, show, save, log, view, fork, common, search, graphs, blocklist
  engine_merge.cpp    merge
  engine_tools.cpp    similar, fptest, invariant checker, fuzzer, run, bporder
tests/
  unit_tests.cpp      unit tests of the foundations (own main, kept out of the main build)
  t1..t8 *.txt        test scripts (t1 is the first transcript from the project PDF)
report.docx           complexity justifications, Bloom filter experiment, testing, assumptions
```

**How one command flows:**
1. `main.cpp` hands the input stream to `Engine::runStream` (`engine_core.cpp`), which reads a line.
2. `Engine::execute` splits the line into words and calls the matching `cmdXxx` function.
3. That function works on the data structures and prints the result. Errors start with `error:`.
4. With `check on`, `checkInvariants` (`engine_tools.cpp`) runs after the command.

---

## 6. Work distribution

Each member owns one part. Owning a part means you can:
- explain how it works and why its structure was chosen;
- point to the code;
- answer viva questions on it;
- run its demo.

You don't need to know the other parts in depth, but read Sections 1 to 5 so you understand how yours connects to them. Each part is about a third of the code and of the report.

### Part A: Khan Armaghan Rasheed (i250532)
**Foundations, explorer, recycle bin, memory and testing tools**

**You own:**

| File | What to know |
|---|---|
| `src/ds.h` | `DynArray` (doubling growth), `RingQueue` (circular buffer, `get(i)`), `Stack`, `HashMap` (separate chaining, rehash above load 0.75), `MinHeap` (bounded top-k), `stableSort` (merge sort), the hashes `hashId`, `fnv1a`, `djb2`, and `tokenize` |
| `src/engine_cmds.cpp` (explorer part) | `cmdPwd`, `cmdCd`, `cmdLs`, `cmdMkdir`, `cmdNew`, `cmdOpen`, `cmdStar`, `cmdProps`, `cmdRm`, `cmdBin`, `cmdRestore`, `cmdEmptyBin` |
| `src/engine_core.cpp` (core part) | `runStream` (script vs interactive, byte-order mark), `execute` (dispatch, usage errors), `promptText` (breadcrumb, 40-char limit), `resolve`/`pathOf` (paths), `validName`, `registerSubtree`/`unregisterSubtree` (path table) |
| `src/tracker.h/.cpp`, `src/main.cpp` | operator new/delete overrides, the pointer set that counts only our own allocations, the allocation report and LEAK exit code |
| `src/engine_tools.cpp` (tools part) | `checkInvariants` (what each invariant checks), `fuzzNext` (LCG random generator), `fuzzCommand`, `cmdFuzz`, `cmdRun`, `cmdCheck` |
| `tests/unit_tests.cpp` | what the 39 checks cover |

**Report sections:** complexity of the foundations, the explorer and the path table; the testing section (invariants, fuzzing, leak report).

**Be able to explain:**
- Why doubling makes `push` O(1) amortised: n pushes copy at most about 2n elements in total.
- How the ring queue wraps around with modulo, and why BFS needs it instead of a plain array.
- How the hash map handles collisions (chaining), and why it rehashes when entries/buckets > 0.75.
- Why `ls` needs a *stable* sort: equal keys keep creation order. Why merge sort and not quicksort.
- How `rm` moves a whole folder to the bin in O(1): detach one pointer from the parent's child list.
- What restore does when the name is taken (`_restored`) or the folder is gone (goes to root).
- How the tracker counts allocations and how a leak would show up.
- What the fuzzer does, why it uses a seed, and how `fuzz_<seed>.txt` replays a run.

**Likely viva questions:**
- *Why a hash map for the path table and not the tree itself?* Walking the tree costs one step per path segment, with a search among children at each level. The hash map gives O(1) expected lookup of a full path.
- *What is the worst case of your hash map?* O(n) if every key lands in one bucket. With a good hash and load ≤ 0.75, the expected time is O(1).
- *Why no recursion in the traversals?* An explicit stack can't overflow the call stack on very deep structures.
- *How do you know there are no leaks?* Every script ends with made = freed and 0 live. A live allocation prints `LEAK` and the program exits with an error code.

**Demo:**
```
mkdir uni
cd uni
new notes.txt
mkdir old
new todo.txt
ls
ls name desc
star todo.txt
ls
props notes.txt
cd old
pwd
cd ..
rm old
bin
restore 1
ls
check on
fuzz 7 2000
```
The final `fuzz` should end with `invariants: all ok`.

---

### Part B: Muhammad Zaryaab (i250553)
**Document text, edits, version control and merge**

**You own:**

| File | What to know |
|---|---|
| `src/avl.h` | `LineNode` (id, text, author, height, subtree size), `LineTree`: `insertAfter`, `erase` (moves the successor *node*, not its data), `select(k)`, `rank(node)`, `rotateLeft`/`rotateRight`, `rebalanceUp`; `TextState` = tree + LineID hash map (`find`, `insertAfterId`, `insertAfterNode`, `erase`) |
| `src/engine.h` | `Op`, `Commit` (p1, p2, tick, depth, ops, bloom, refs, stamps), `Doc` (text, staged, head) |
| `src/engine_core.cpp` (versions part) | `cmdAs` (add/insert/edit/delete/embed → op), `stageOp`, `applyOp`/`applyInverse`, `replayChain`, `makeCommit`, `retain`/`release` (reference counting, cascading free), `setHead`, `stampAncestors`/`findLCA` |
| `src/engine_cmds.cpp` (versions part) | `cmdShow`/`showLines` (status line, embed expansion), `cmdAuthors`, `cmdSave`, `cmdDiscard`, `cmdLog`, `cmdView`, `cmdFork`, `cmdCommon` |
| `src/engine_merge.cpp` | `cmdMerge`: incoming commits on a stack, the touched set, the replay rules (applied/skipped/kept/noted), the conflict prompt, remembered answers, abort leaving nothing changed, the merge commit with two parents |

**Report sections:** complexity of the AVL tree operations, save/discard, log/view/fork/common, and merge.

**Be able to explain:**
- Why lines are identified by LineID, not line number (Section 3.3).
- How an order-statistic tree finds line k: at each node compare k with the left subtree's size, then go left, stop, or go right with k reduced.
- How `rank` computes a node's line number by walking up and adding left-subtree sizes.
- AVL rotations, and why balancing matters: appending lines at the end would turn an unbalanced tree into a linked list.
- Why commits store ops, not copies, and how `view` replays them oldest first using a stack.
- Reference counting: what counts as a reference (child commits + document heads), and when a commit is freed.
- How the LCA is found with stamping: mark all of A's ancestors, then find the deepest marked ancestor of B.
- Every merge case: applied, skipped, conflict (edit/edit, delete/edit, edit/delete), the note for a missing anchor, and what keep/take/abort do.

**Likely viva questions:**
- *Why not an array for the lines?* Inserting in the middle shifts everything, which is O(N). The tree does insert, delete, select and rank all in O(log N).
- *Why not a linked list?* Finding line k is O(N).
- *What happens to the LineID map when a node is erased?* The tree moves the successor node itself instead of copying its data, so the pointers stored in the map stay valid.
- *What is the time of a merge?* Replaying the incoming ops, each with an O(1) LineID lookup and an O(log N) tree update, plus the LCA search, which is linear in the commits visited.
- *What if the user aborts?* All work happens on a copy, so the target document is untouched.

**Demo:**
```
new recipes.txt
open recipes.txt
as alice add "Pancakes need eggs and flour."
as bob add "Serve with honey."
save
fork recipes.txt vegan.txt
open vegan.txt
as carol edit 1 "Pancakes need flax and flour."
save
open recipes.txt
as alice edit 1 "Pancakes need eggs, flour and milk."
save
log
view c2
common recipes.txt vegan.txt
merge vegan.txt into recipes.txt
```
When asked, answer `keep` or `take`. Then run `show` and `log`; the log shows the merge commit.

---

### Part C: Muhammad Abdul Wasay (i250937)
**Search, Bloom filters, blocklist, link and embed graphs, similarity**

**You own:**

| File | What to know |
|---|---|
| `src/bptree.h/.cpp` | `BPlusTree`: `add`, `remove`, `collectPrefix` (descend once, then follow leaf links), leaf and internal splits (`insertRec`), borrow/merge on delete (`removeRec`, `fixChild`), `fixSeparators`, `purgeFiles`, `copyFile`, `verify`; order `BPTREE_ORDER = 4`, and `bporder` to change it |
| `src/bloom.h` | `Bloom` (`add`, `has`, `orWith`; positions (h1 + i·h2) mod m from FNV-1a and djb2), `CountingBloom` (`add`, `remove`, counters capped at 15, `mayContain`) |
| `src/graph.h` | `DocGraph`: out/in adjacency lists with counts, unresolved lists, `bumpEdge`, `bumpUnresolved`, `findPath` (iterative DFS), `findCycle`, `copyFrom`/`swapWith` (trial copy for the cycle check) |
| `src/engine_core.cpp` (derived part) | `scanRefs` (finding `[[…]]` and `{{embed:…}}`), `opDeltas`, `applyRefDelta`, `resolvePending` (broken link becomes real), `updateDerived` (update graphs on save, reject embed cycles), `indexOp` (update the B+ tree), `addTokensToBloom`, `warnBlocked`, `isBlockedToken` |
| `src/engine_cmds.cpp` (search part) | `cmdSearch`, `cmdBacklinks`, `cmdRelated` (BFS), `cmdBroken`, `cmdOrphans`, `cmdBlock`, `cmdBlocked` |
| `src/engine_tools.cpp` (similarity part) | `cmdSimilar` (shingles, Bloom estimate vs exact, bounded min-heap for top k, fork-related note), `cmdFptest` (measured vs formula) |

**Report sections:** complexity of the B+ tree and search, graphs and BFS/DFS, similarity; the **Bloom filter false-positive experiment** (the fptest tables).

**Be able to explain:**
- Why search uses a B+ tree and not a hash map: **prefix search** needs words in sorted order.
- How a leaf split works: floor(n/2) keys stay left, and the first right key is *copied* up. In an internal split the middle key *moves* up.
- How delete keeps every node at least half full: borrow from a sibling (left first), otherwise merge.
- What a Bloom filter answers ("definitely not" or "maybe"), why there are no false negatives, and the formula (1 − e^(−kn/m))^k.
- Why each commit's filter starts as a copy of its parent's, and why a merge commit's filter is the OR of both parents' filters.
- Why the blocklist needs a *counting* Bloom filter: unblocking must remove a word without breaking other words that share its bits.
- Why adjacency lists and not a matrix (the graph is sparse), and why both directions are stored (`backlinks` is then instant).
- How the embed cycle check works: an embed A → B is safe only if B can't already reach A, which one DFS answers.
- How `similar` scores containment with shingles, and why the min-heap keeps only the top k.

**Likely viva questions:**
- *What is the order of your B+ tree, and why does fuzzing use 3?* The default is 4. Order 3 makes splits and merges happen far more often, so the fuzzer tests them hard.
- *What is the false-positive rate for m=640, k=7, n=64?* The formula gives about 0.82%, and we measured 0.83% over 10,000 queries.
- *Why are counters capped at 15, and what happens then?* A saturated counter is never decremented. That can leave a stale "maybe", never a missed ban, and the exact hash set always makes the final decision.
- *What happens to a link to a document that doesn't exist yet?* It is stored as unresolved (shown by `broken`) and becomes a real edge when that document is created or restored.
- *Time of `related h`?* BFS is O(V + E) over the documents reached.

**Demo:**
```
mkdir food
cd food
new breakfast.txt
new recipes.txt
new shopping.txt
open breakfast.txt
as a add "Go to [[recipes.txt]] for pancakes."
save
open recipes.txt
as a add "See [[shopping.txt]] and [[ghost.txt]]."
as a add "Pancakes need eggs."
save
backlinks
related 2
broken
orphans
search pancakes
search pan*
as a embed breakfast.txt
save
show
open breakfast.txt
as a embed recipes.txt
block eggs
open recipes.txt
as a add "More eggs please."
blocked
save
fork recipes.txt copy.txt
similar 3
fptest bloom 640 7 64
```
What you should see:
- `show` prints breakfast.txt's line indented inside recipes.txt.
- `as a embed recipes.txt` is **refused** with `recipes.txt -> breakfast.txt -> recipes.txt`. The cycle check uses the saved embed graph, which is why the demo saves before this step.
- The blocked word "eggs" gives a warning.
- `similar 3` ranks recipes.txt and copy.txt at 100%, with the note `fork-related`.
- `fptest` prints formula 0.82% against measured 0.83%.

---

## 7. Before the demo (everyone)

1. Build from the submitted zip on your own laptop, using the commands in Section 2, and run `tests/t1_food.txt`.
2. Run your own part's demo commands once, so nothing surprises you.
3. Be ready to open your files and point to the functions listed for your part.
4. If the TA asks about another member's part, give the one-line idea from Section 3 and say who owns it.
