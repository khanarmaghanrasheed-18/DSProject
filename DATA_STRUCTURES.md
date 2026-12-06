# PaperTrail: the project and its data structures

This guide has three parts:

- **Part 1** explains what the program does, one idea at a time, in plain words. It defines every term used later, such as "op", "staging queue", "commit", "LineID", "merge" and "backlink".
- **Part 2** goes through each data structure: what it is, which of those ideas it serves, and why it was chosen over the alternatives.
- **Part 3** follows a single `save` through all of the structures.

Read Part 1 first. Part 2 only makes sense once you know what a staging queue or a commit is.

All structures are hand-written. No STL containers or algorithms are used. The only library pieces are `std::string`, `iostream` and `fstream`, plus `malloc`/`free` and `<new>` for the allocation tracker.

---

# Part 1: The project, idea by idea

## 1.1 What PaperTrail is

PaperTrail is a **terminal program**. You type commands at a prompt and it prints results. Think of it as three tools in one:

1. **A file explorer**, like Windows Explorer but in text. You make folders and text documents, move between folders, list contents, delete to a recycle bin and restore.
2. **A text editor** with several people editing. Every line remembers who wrote it.
3. **A version-control system, a small Git.** You save versions, see the history, copy a document into a new branch (**fork**) and combine two branches again (**merge**). When both sides changed the same line, you are asked which to keep.

On top of that it has search, links between documents, a similarity checker, a banned-word list, and testing tools that prove the structures stay correct.

There is no real disk storage. Everything lives in memory while the program runs. You can type commands by hand, or put them in a text file and run `papertrail script.txt`. In that case each command is echoed after the prompt, so the output reads like a transcript.

A short session (from `tests/t2_history.txt`):

```
root $ new recipes.txt
created recipes.txt (F1)
root $ open recipes.txt
root > recipes.txt $ as alice add "Pancakes need eggs and flour."
staged InsertLine(L1)
root > recipes.txt $ as bob add "Serve with honey."
staged InsertLine(L2)
root > recipes.txt $ save
saved c2 (2 ops)
```

Three kinds of ID appear here, and you will see them everywhere:

| ID | Example | Names a… | Given out |
|---|---|---|---|
| FileID | `F1` | document | when the document is created; never reused |
| LineID | `L1` | single line of text | when the line is created; never reused, never changes |
| CommitID | `c2` | saved version | on every save, fork root or merge |

## 1.2 The explorer: folders, files and paths

- The storage is a **tree**. `root` is the top folder. A folder holds any number of folders and documents, in the order they were created.
- **Commands:**
  - `mkdir name` makes a folder.
  - `new name` makes a document.
  - `cd path` moves into a folder.
  - `pwd` prints where you are.
  - `ls` lists the current folder. Starred files come first, then folders, then the rest. It can sort by name, time, size or extension.
  - `star`/`unstar` mark favourites.
  - `props` shows a document's details.
- **Paths** are written like `/food/recipes.txt` (absolute, from root) or `recipes.txt`, `../x.txt` (relative to where you are).
- **The prompt is a breadcrumb.** `root > food > recipes.txt $` means you are in folder `food` with `recipes.txt` open. A long breadcrumb is shortened to fit 40 characters.
- **One document is "open" at a time** (`open name`). Editing commands act on the open document.

## 1.3 Documents, lines, authors and the LineID idea

- A document is a list of lines, at most 5,000, each at most 200 characters.
- Each line stores its **text**, its **author** (who last wrote it) and its **LineID**.
- **Editing commands** all start with `as <author>`, which says who is making the change:
  - `as alice add "text"` adds a line at the end.
  - `as alice insert 3 "text"` inserts so the new line becomes line 3.
  - `as alice edit 3 "text"` replaces line 3.
  - `as alice delete 3` removes line 3.
  - `as alice embed other.txt` adds a line `{{embed:other.txt}}` (see 1.11).
- `show` prints the document with line numbers and authors, then a status line:
  ```
  1 [alice] Pancakes need eggs and flour.
  2 [bob] Serve with honey.
  recipes.txt | head c2 | 2 lines | staged 0 | links out 0 | backlinks 0 | blocked 0
  ```

**Why LineIDs matter (the central idea of the whole project).** A line *number* changes all the time. Insert a line at the top and every other line moves down by one. Two branches of the same document soon disagree about what "line 3" is. So the program never remembers changes by line number. It uses the LineID, a permanent name for that line. "L2 was edited" means the same line on every branch, wherever it now sits. Line numbers are only for the user's display and commands.

This creates two lookups that must both be fast:
- line number → line (for `edit 3`), and
- LineID → line, and then that line's current number (for merges, search results and warnings).

## 1.4 Ops: the record of one change

Every edit produces an **op** (operation), a small record of exactly what changed:

| Op | Records | Printed as |
|---|---|---|
| InsertLine | the new LineID, the **anchor** (the LineID of the line it was placed after, or "top"), the text and author | `staged InsertLine(L4)` |
| DeleteLine | the LineID, the line before it, the old text and old author, and who deleted it | `staged DeleteLine(L3)` |
| EditLine | the LineID, old text and new text, old author and new author | `staged EditLine(L2)` |

- Because every op keeps both the before and the after, each op can be **undone** (its *inverse*): insert ↔ delete, edit back to the old text.
- Ops refer to lines by LineID and anchor, never by number. So an op can be **replayed** on a different branch, and it still finds the right line.

## 1.5 Staging, save and discard

This works like `git add` and `git commit`:

- An edit changes the open document's text **immediately**, so `show` displays it. The op is also put in the document's **staging queue**, a waiting list of changes not yet saved. `staged 3` in the status line is the length of this queue.
- **`save`** takes everything in the staging queue and turns it into one **commit** (a saved version). The queue is then empty. Example: `saved c4 (2 ops)`.
- **`discard`** throws away the staged changes. It undoes them newest first, using each op's inverse, so the text goes back to how it was at the last save.
- Some things are only updated on save, not on every keystroke: the search index, the link and embed graphs, and the commit's Bloom filter. Until you save, search and backlinks reflect the saved versions.

## 1.6 Commits and history

- A **commit** is one saved version. It stores:
  - its **parent** (the commit before it);
  - the **ops** that turn the parent into this version (*not* a full copy of the text);
  - a **tick** (the time it was made);
  - a **depth** (how many commits back to the start);
  - a **Bloom filter** of its words (see 1.10).
- **Time is a tick counter**, not the clock. Every command you type is one tick. It appears as `t=14` in `log` and `ls`.
- Every new document starts with an empty **root commit**, for example `c1 depth 0 root`.
- The document's **head** is its newest commit. Following parents from the head walks back through history.
- **`log`** prints the history, newest first:
  ```
  c4 t=14 depth 2 ops 1 authors alice
  c2 t=6 depth 1 ops 3 authors alice, bob
  c1 t=1 depth 0 root
  ```
- **`view c2`** rebuilds the text as it was at `c2`, read-only. It starts from an empty document and replays the ops of c1, then c2, oldest first. This works because commits store ops, not snapshots.

## 1.7 Fork and common ancestor

- **`fork recipes.txt vegan.txt`** creates a new document whose head is the *same* commit as recipes.txt's head. The two documents now share history up to that point and then go their own ways. This is a branch.
- The history is therefore not a single line but a **DAG** (directed acyclic graph). Commits can have several children (after a fork), and a merge commit has two parents.
- **`common a b`** finds the **lowest common ancestor (LCA)**: the newest commit both histories contain. It is where the two branches split. It also lists the commits each side has made since:
  ```
  common ancestor: c2 (depth 1)
  recipes.txt is 1 commit ahead (c4)
  vegan.txt is 1 commit ahead (c3)
  ```
- **Freeing history.** A commit may be shared by many documents and child commits. It can only be deleted when nothing uses it any more. This is what reference counting (Part 2, §9) is for.

## 1.8 Merge and conflicts

**`merge vegan.txt into recipes.txt`** brings vegan.txt's changes into recipes.txt. Both documents must have nothing staged. The steps are:

1. Find the LCA of the two documents.
2. Collect the **incoming** commits: those on vegan.txt's side since the LCA. Replay their ops oldest first onto a working copy of recipes.txt.
3. Before replaying, record which lines **the target (recipes.txt) itself changed** since the LCA. This is the *touched set*.
4. For each incoming op, using the LineID to find the line:
   - The line was not touched by the target: the op is simply **applied**.
   - The target already has the same result (for example the line is already deleted, or already has this text): the op is **skipped**.
   - Both sides changed the same line: this is a **conflict**. The program shows both versions and asks:
     ```
     conflict on L1 (edit vs edit)
     current : "Pancakes need eggs, flour and milk."
     incoming: "Pancakes need flax and flour."
     choose keep or take (or abort):
     ```
     `keep` keeps the target's version, `take` uses the incoming one, and `abort` cancels the whole merge with nothing changed. The answer is remembered, so later ops on that line are not asked again. The conflict kinds are edit vs edit, delete vs edit and edit vs delete.
   - An inserted line whose anchor line no longer exists is put at the end, and a **note** is printed.
5. If the merge succeeds, a **merge commit** with *two* parents is created:
   ```
   merged vegan.txt into recipes.txt as c5: 1 applied, 0 skipped, 1 kept, 0 noted
   ```
   If anything fails (abort, line limit, embed cycle), the target is left exactly as it was.

## 1.9 Recycle bin

- **`rm name`** moves a document or a whole folder into the bin, which is numbered. It disappears from the explorer, search and graphs.
- **`bin`** lists the bin.
- **`restore n`** puts item n back. If the name is now taken, it gets the suffix `_restored`. If the original folder is gone, it goes to root.
- **`emptybin`** deletes permanently. The documents are freed, their words are removed from the search index, and their history commits are released. A commit is freed only if no other document still uses it.

## 1.10 Search

- **`search honey`** finds every line, in every live document, containing the word "honey". It prints `document:lineNumber [author] text`.
- **`search pan*`** is a **prefix search**: every word beginning with "pan" (pancakes, pan, pantry…).
- Words are found through one global **index**: word → list of (FileID, LineID) where it occurs. The program keeps it up to date on save, merge, fork and emptybin.
- **Bloom pre-check:** before an exact search, each document's head commit has a small **Bloom filter**, a compact bit array that can say "this word is definitely not in this document". If every filter says no, the index is not even consulted. The summary line reports how many documents passed: `(bloom: 2 of 3 documents passed)`.

## 1.11 Links, embeds and the document graph

- Writing `[[market.txt]]` in a line creates a **link** from this document to market.txt. This is like a wiki link.
- Writing `{{embed:intro.txt}}` (or using `as x embed intro.txt`) **embeds** intro.txt. When this document is shown, intro.txt's lines are printed in place, indented.
- These form two directed graphs over documents: the **link graph** and the **embed graph**.
- **Commands:**
  - `backlinks`: which documents link *to* the open one.
  - `related h`: all documents reachable within h link steps, with their distance:
    ```
    1 breakfast.txt
    1 shopping.txt
    2 market.txt
    ```
  - `broken`: links to documents that do not exist. They are remembered, and turn into real links if such a document is created later.
  - `orphans`: documents nothing links to.
- **Embed cycles are forbidden.** If A embeds B and B embeds A, `show` would loop forever. The program refuses an embed, save or merge that would close a cycle, and prints the cycle:
  ```
  error: embed rejected, it would create a cycle
    a.txt -> b.txt -> a.txt
  ```

## 1.12 Similarity checker

- **`similar k [percent]`** finds the k most similar pairs of documents.
- **Shingles:** each document is cut into overlapping groups of 3 consecutive words. Similar texts share many shingles.
- **Containment score:** the share of A's shingles that also appear in B (and the other way; the larger is used).
- The score is computed two ways and both are shown:
  - with a **Bloom filter** of each document's shingles (fast, may overestimate slightly);
  - **exactly** with a hash set.
- If the pair share history, the note `fork-related (LCA cN)` is added.

## 1.13 Blocklist

- **`block spam`** bans a word. **`unblock spam`** lifts the ban. **`blocked`** lists banned words alphabetically.
- When a line containing a banned word is added, edited or merged, a warning is printed: `warning: line 3 contains blocked word "spam"`. The status line shows `blocked N`, the number of lines containing banned words.
- A **counting Bloom filter** answers most checks without looking up the exact word list.

## 1.14 Testing tools

- **`check on`**: after every command, an invariant checker verifies that all structures agree with each other:
  - the trees are balanced;
  - sizes are correct;
  - the index matches the text;
  - the graphs match the links;
  - reference counts are right;
  - there are no embed cycles.
- **`fuzz seed count`**: generates `count` random commands from a seed and runs them with the checker on. It writes them to `fuzz_<seed>.txt` so any failure can be replayed exactly.
- **`fptest bloom m k n`**: measures a Bloom filter's false-positive rate and compares it with the formula (1 − e^(−kn/m))^k.
- **`run file`** runs a script file.
- **Allocation report:** at exit, the program prints `allocations: X made, Y freed, 0 live`, which proves no memory leaked.

---

# Part 2: Each data structure and where it is used

Section references like "(1.5)" point back to the ideas in Part 1.

## 1. Dynamic array (`DynArray<T>`, `src/ds.h`)

**What it is:** a growable array that doubles its capacity when full, so `push` is O(1) amortised.

**Where it's used:**
- **Explorer (1.2):** the children of each folder, in creation order (`Node::kids`).
- **Graphs (1.11):** each document's outgoing and incoming link lists, and its list of broken links.
- **Search index (1.10):** each word's posting list, the sorted list of (FileID, LineID) where it occurs.
- **All documents** in FileID order (`Engine::docs`), and the **recycle bin** items (1.9).
- **Storage** under the stack and the min-heap.
- **Temporary lists:** the words of a line, search hits, `ls` entries waiting to be sorted.

**Why it's the best choice:**
- These lists are read in order far more often than they change, and a contiguous array is the fastest structure to scan.
- They must keep insertion order. The spec says folder children appear in creation order, which an array does naturally.
- Posting lists must stay sorted and are usually short, so inserting into a sorted array is cheaper in practice than a linked structure.
- Doubling the capacity, rather than growing by a fixed amount, is what makes `push` O(1) amortised: n pushes copy at most about 2n elements in total.

## 2. Ring queue (`RingQueue<T>`, `src/ds.h`)

**What it is:** a circular buffer with `push` (at the back), `pop` (from the front), `get(i)` (the i-th item from the front) and `size`. It doubles when full and never overwrites.

**Where it's used:**
- **The staging queue of each document (1.5)** (`Doc::staged`): every `as …` edit pushes its op here until `save` or `discard`.
- **The op list of each commit (1.6)** (`Commit::ops`). On `save`, the staging queue is *swapped* into the new commit in O(1), so nothing is copied.
- **`related h` (1.11):** the BFS queue of documents still to visit.
- **Debug helper:** level-by-level printing of the B+ tree (`describe()`).

**Why it's the best choice:**
- Ops must be replayed in the order they happened, which is first in, first out.
- `view` and `merge` read a commit's ops many times without destroying them (1.6, 1.8). `get(i)` gives indexed access, so the code loops with `get(i)` and never pops, as the spec requires.
- `discard` undoes staged ops newest first (1.5). With `get(i)` we loop backwards, with no second structure needed.
- BFS needs O(1) add and remove. A plain array would shift every element on each remove (O(n)), and the circular buffer avoids that.

## 3. Stack (`Stack<T>`, `src/ds.h`, built on the dynamic array)

**What it is:** last in, first out.

**Where it's used:**
- **`view` and rebuilding a version (1.6):** walking up parents from a commit visits the newest commit first, but ops must be applied oldest first. Push each commit while walking up, then pop: the order is reversed.
- **Merge (1.8):** the incoming commits are collected the same way and popped oldest first.
- **Embed cycle check (1.11):** iterative depth-first search (DFS) with an explicit stack (`DocGraph::findPath`, `findCycle`).
- **Common ancestor (1.7):** walking all ancestors of a commit to mark them.
- **Freeing history (1.9):** the cascading free in reference counting.
- **Freeing a document's line tree** without recursion.

**Why it's the best choice:**
- Reversing a sequence is exactly what a stack does.
- Using an explicit stack instead of recursion means very long histories or embed chains can never overflow the program's call stack. The spec also asks for an iterative DFS.

## 4. Hash map (`HashMap<K,V,H>`, `src/ds.h`)

**What it is:** separate chaining (each bucket holds a small list). When entries/buckets goes above 0.75, the bucket count doubles and everything is reinserted. Integer keys use the spec's integer hash; strings use FNV-1a.

**Where it's used:**

| Map | Key → Value | Serves |
|---|---|---|
| Path table (`paths`) | `"/food/recipes.txt"` → explorer node | `open`, `cd`, resolving links and embeds (1.2, 1.11) |
| `files` | FileID → document | turning an index hit or graph edge back into a document (1.10, 1.11) |
| `commits` | CommitID → commit | `view c2`, freeing commits (1.6, 1.9) |
| **LineID map** (one per document text) | LineID → that line's tree node | every op, merge and search result finds its line instantly (1.3) |
| Graph vertex index (`DocGraph::byFile`) | FileID → graph vertex | jumping to a document's link lists (1.11) |
| Exact sets (`StrSet`, `IdSet`) | word / shingle / ID → present | blocked words (1.13), shingles (1.12), merge's touched set and remembered answers (1.8), visited marks in BFS/DFS |

**Why it's the best choice:**
- All of these are pure "find by key" lookups with no ordering needed.
- A hash map gives O(1) expected time, compared with O(log n) for a balanced tree or O(n) for a list.
- Keeping the load at 0.75 or below keeps chains short.
- Chaining makes deletion simple, which matters because documents, commits and lines are removed all the time.
- **The LineID map is what makes the LineID idea (1.3) work.** An op says "edit L7". The map finds L7's node in O(1) on whichever branch you are on. The line tree (§8) then tells you its current line number.

## 5. Bounded min-heap (`MinHeap<T>`, `src/ds.h`)

**What it is:** a binary heap that holds at most k items. Its root is the *weakest* of the k best items seen so far.

**Where it's used:** `similar k` (1.12), to keep the k most similar pairs while scanning all pairs. With 50 documents that is up to 1,225 pairs.

**Why it's the best choice:**
- A new pair only has to beat the root. If it does, replace the root and sift down, which costs O(log k).
- The total is O(P² log k), instead of sorting all P² pairs.
- It needs only O(k) memory.
- Ties are broken by visit order, so equal scores always come out in the same order.

## 6. Stable sort (`stableSort`, merge sort, `src/ds.h`)

**Where it's used:**
- `ls` sorted by name, time, size or extension, ascending or descending (1.2).
- `blocked`, the alphabetical list (1.13).
- Prefix search results, sorted by (FileID, LineID) before duplicates are removed (1.10).
- The commit lists printed by `common` (1.7).

**Why it's the best choice:**
- The spec requires *stability*: two `.txt` files must keep their creation order when sorted by extension.
- Merge sort is stable and always O(n log n). Insertion sort is also stable but O(n²) in the worst case.
- Descending order flips the comparison instead of reversing the list, so ties still keep their original order.

## 7. N-ary tree (`Node`, the explorer, `src/engine.h`)

**What it is:** each node has a name, a type (folder or file), a parent pointer, and an array of children. File nodes point to their document.

**Where it's used:**
- The folder structure itself (1.2): `mkdir`, `cd`, `ls`, `pwd`, the breadcrumb prompt.
- The recycle bin (1.9): `rm` detaches a whole subtree by changing one pointer, and `restore` reattaches it.

**Why it's the best choice:**
- A file system *is* a tree where a folder can have any number of children, so an N-ary tree models it directly.
- Parent pointers make `cd ..`, `pwd` and building a path simple upward walks.
- Moving a folder and everything in it to the bin is O(1) relinking, with no copying.
- The path table (§4) sits beside the tree, so a path is found in O(1) instead of walking down segment by segment.

## 8. Order-statistic AVL tree (`LineTree`, `src/avl.h`)

**What it is:** a self-balancing binary tree whose in-order sequence of nodes *is* the line order of the document. Each node stores LineID, text, author, height and **subtree size**.

Operations, all O(log N):
- insert after a given line;
- erase a line;
- `select(k)`: find the node at line k;
- `rank(node)`: find a node's line number.

**Where it's used:** the text of every document (1.3), the working copy during a merge (1.8), and the temporary text rebuilt by `view` (1.6).

**Why it's the best choice:**
- The editor needs both directions from 1.3:
  - "go to line k", for `edit 5`;
  - "what line number is L7 now?", for search results, warnings and merge output.

| Structure | Line k | Insert/delete in middle | LineID → number |
|---|---|---|---|
| Array | O(1) | O(N), everything shifts | O(N) |
| Linked list | O(N) | O(1) | O(N) |
| **Order-statistic AVL** | **O(log N)** | **O(log N)** | **O(log N)** (with the LineID map) |

- Subtree sizes let the tree count positions while walking down, which is how `select` and `rank` work.
- AVL balancing keeps the height around 1.44·log₂N, even when lines are always added at the end. That pattern would turn an unbalanced tree into a linked list.
- There are no keys. A line's position comes from *where it was inserted* ("after L3"), which is exactly how anchors in ops work (1.4).
- When a node is erased, the tree moves the successor *node* instead of copying its data. So the pointers stored in the LineID map always stay valid.

## 9. Commit DAG with reference counting (`Commit`, `src/engine.h`)

**What it is:** each commit has one parent (two for a merge commit), a tick, a depth, its op queue (§2), its Bloom filter (§11) and a **reference count**.

**Where it's used:** `save`, `log`, `view`, `fork`, `common`, `merge` (1.5–1.8), and freeing history on `emptybin` (1.9).

**Why it's the best choice:**
- History with forks and merges *is* a directed acyclic graph. A plain list cannot represent a commit with two parents.
- **Storing ops, not full copies,** keeps commits small. It also makes merging possible: ops use LineIDs, so they can be replayed on a branch whose line numbers differ.
- **Reference counting:** a commit's count is the number of child commits plus document heads pointing at it.
  - It is freed exactly when the count reaches 0, meaning nothing can reach it any more.
  - Freeing it lowers its parent's count, which may free the parent too. This cascade is done iteratively with a stack.
  - A forked branch's shared history stays alive as long as either branch uses it.
- **Stamping for the common ancestor:**
  1. Walk all ancestors of A and stamp each with a fresh number.
  2. Walk B's ancestors; the deepest stamped one is the LCA.

  Each search uses a new stamp number, so no "clear all marks" pass is needed. The cost is O(number of commits).

## 10. B+ tree inverted index (`BPlusTree`, `src/bptree.*`)

**What it is:** one global tree mapping each word to its posting list of (FileID, LineID).
- All words live in the leaves, in sorted order, and the leaves are linked left to right.
- Internal nodes only guide the search.
- The order is a constant (`BPTREE_ORDER = 4`), set to 3 during fuzz runs so splits and merges happen often.
- Inserting splits full nodes. Deleting borrows from a sibling or merges with it.

**Where it's used:** `search word` and `search prefix*` (1.10). It is updated on save, merge and fork, and purged on emptybin.

**Why it's the best choice:**
- **Prefix search needs sorted keys.** A hash map finds "pancakes" but cannot list "every word starting with pan".
- In a B+ tree you walk down once to the first word ≥ "pan", then follow the leaf links until words stop starting with "pan". That costs O(log T + matches) for T distinct words.
- The tree stays balanced under inserts and deletes: all leaves are at the same depth and every node is at least half full. So exact search is always O(log T).

## 11. Bloom filter (`Bloom`, `src/bloom.h`)

**What it is:** a bit array. Adding a word sets k bit positions, computed by double hashing as (h1 + i·h2) mod m. A query answers "definitely absent" (some bit is 0) or "probably present" (all k bits are 1).

**Where it's used:**
1. **Commit filters (1.10):** every commit has a 4 KB filter (k = 3) of the words in the document at that commit.
   - `search` checks each document's head filter first and skips the index entirely if all filters say no.
   - A new commit starts from its parent's filter and adds the new words.
   - A merge commit's filter is the bitwise OR of both parents' filters.
2. **Similarity (1.12):** each document gets a filter of its shingles (m = 10n, k = 7) to estimate containment quickly.
3. **`fptest` (1.14):** measuring the false-positive rate against the formula.

**Why it's the best choice:**
- A query costs O(k), and a filter takes a fixed, small amount of memory no matter how many words it holds.
- It never gives a false negative, so skipping a document whose filter says "absent" is always safe.
- A false positive only costs one extra index lookup, which is cheap.
- Copying a parent's filter and ORing two filters are trivial operations on bit arrays.
- Deleted words cannot have their bits cleared. That only adds false positives, never wrong answers.

## 12. Counting Bloom filter (`CountingBloom`, `src/bloom.h`)

**What it is:** like a Bloom filter, but with small counters instead of bits: 1,024 counters, k = 3, each capped at 15. An exact hash set of banned words sits behind it.

**Where it's used:** the blocklist (1.13): `block`, `unblock`, `blocked`, the warnings, and the `blocked` count in the status line.

**Why it's the best choice:**
- Words can be **unblocked**. A plain Bloom filter cannot delete: clearing "spam"'s bits might also clear a bit that "scam" shares, and "scam" would wrongly stop being blocked. Counters can be decremented safely.
- Every word of every edited line is checked, and almost none are banned. If any of the k counters is 0, the answer is "not banned" in O(k) without touching the hash set. The `exact lookups avoided` figure counts how often this happens.
- A counter that reaches 15 is never decremented. This can leave a stale "maybe", but never a missed ban, and the exact set always makes the final decision.

## 13. Link graph and embed graph (`DocGraph`, `src/graph.h`)

**What it is:** a directed graph with one vertex per live document.
- Each vertex has two adjacency lists (dynamic arrays): **outgoing** and **incoming**. Each edge is (FileID, count).
- Each vertex also has an **unresolved** list for links to documents that do not exist yet.
- The same class is used twice: once for `[[links]]` and once for `{{embed:...}}`.

**Where it's used (1.11):**
- `backlinks` reads the incoming list.
- `related h` is a BFS along outgoing edges, using the ring queue.
- `broken` reads the unresolved lists.
- `orphans` lists documents with an empty incoming list.
- The embed cycle check is a DFS before `embed`, `save` and `merge`.
- `show` uses the embed graph to expand embeds.

**Why it's the best choice:**
- **Adjacency lists, not a matrix:** each document links to only a few others, so the graph is sparse. Lists take O(V + E) memory and visit only real edges, so BFS and DFS run in O(V + E). A 50×50 matrix would be mostly zeros, and every scan would check all of them.
- **Both directions are stored**, so `backlinks` is just the incoming list, with no scan of every document.
- **Counts on edges:** a document may link to the same target twice. The edge disappears only when the last link is removed.
- **Unresolved lists:** a link to a missing document is remembered and becomes a real edge as soon as that document is created or restored.
- **DFS for cycles:** adding an embed A → B is safe only if B cannot already reach A. One DFS from B answers that in O(V + E), and the path it finds is the cycle that gets printed.

## Quick map: idea → structures

| Idea (Part 1) | Structures |
|---|---|
| Explorer, paths (1.2) | N-ary tree, path hash map, dynamic array, stable sort |
| Lines and LineIDs (1.3) | Order-statistic AVL tree + LineID hash map |
| Ops, staging, save, discard (1.4–1.5) | Ring queue |
| Commits, log, view (1.6) | Commit DAG, ring queue, stack |
| Fork, common ancestor (1.7) | Commit DAG, stamping with a stack, reference counting |
| Merge (1.8) | Stack, AVL working copy, hash sets (touched lines, answers) |
| Recycle bin (1.9) | N-ary tree relinking, reference counting |
| Search (1.10) | B+ tree, Bloom filter per commit |
| Links and embeds (1.11) | Graph with adjacency lists, ring queue (BFS), stack (DFS) |
| Similarity (1.12) | Hash sets of shingles, Bloom filters, bounded min-heap |
| Blocklist (1.13) | Counting Bloom filter + hash set |

---

# Part 3: How the structures work together on one `save`

Say recipes.txt has 3 staged ops and you type `save`:

1. **Commit DAG + ring queue.** A new commit is created with the old head as its parent, and the parent's reference count goes up. The staging queue is swapped into the commit's op queue. The document's head moves to the new commit.
2. **Bloom filter.** The new commit's filter starts as a copy of the parent's, and the words of inserted and edited lines are added.
3. **B+ tree.** Each op updates the index:
   - an insert adds postings;
   - a delete removes them;
   - an edit changes only the words that differ.
4. **Graphs.** Each op's added or removed `[[links]]` and `{{embed}}`s update the link and embed graphs. A new embed edge is checked with DFS first. If it would form a cycle, the whole save is refused and nothing changes.
5. **AVL tree + LineID map.** Nothing to do. They already hold the new text, because edits apply immediately (1.5).

With `check on`, the invariant checker then confirms that all of these still agree. `fuzz` repeats this kind of check across thousands of random commands.
