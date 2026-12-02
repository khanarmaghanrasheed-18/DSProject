# PaperTrail: where each data structure is used and why

This guide covers each structure in turn: where it lives in the code, what the program uses it for, and why it is the right choice there. Read it before the demo. Examiners often ask "why this structure and not another?"

All structures are hand-written. No STL containers or algorithms are used, only `std::string`, `iostream` and `fstream`.

---

## 1. Dynamic array (`DynArray<T>`, `src/ds.h`)

**What it is:** a growable array that doubles its capacity when full, so `push` is O(1) amortised.

**Where it's used:**
- The children of a folder in the explorer tree, in creation order (`Node::kids`).
- The incoming and outgoing adjacency lists of the link and embed graphs (`Vertex::out`, `Vertex::in`), and their unresolved-link lists.
- The storage under the stack and the min-heap.
- Posting lists in the B+ tree: the (FileID, LineID) pairs for one word.
- The list of all documents in FileID order (`Engine::docs`) and the recycle-bin items.
- Temporary lists everywhere: tokens of a line, search hits, `ls` entries to sort.

**Why it's the best choice:**
- Most of these lists are read in order far more often than they change, and a contiguous array is the fastest structure to scan.
- They must keep insertion order. The spec says children appear in creation order and edges in the order first created, which an array does naturally.
- The heap and stack only ever add or remove at the end, which is O(1) on an array.
- Posting lists must stay sorted and are usually short, so inserting into a sorted array is cheaper in practice than a linked structure.
- Doubling the capacity, rather than adding a fixed amount, is what makes `push` O(1) amortised: n pushes copy at most about 2n elements in total.

---

## 2. Ring queue (`RingQueue<T>`, `src/ds.h`)

**What it is:** a circular buffer with `push`, `pop`, `get(i)` (the i-th item from the front) and `size`. It doubles when full and never overwrites.

**Where it's used:**
- **The staging queue of each document** (`Doc::staged`): every edit is pushed as an op until `save`.
- **The op queue of each commit** (`Commit::ops`). On `save` the staging queue is swapped into the commit in O(1), so nothing is copied.
- **BFS** in `related <h>`, as the queue of documents to visit.
- Level-by-level traversal in the B+ tree's `describe()` helper.

**Why it's the best choice:**
- Ops must be replayed in the order they happened, which is first in, first out.
- Merge and view need to read a commit's ops without destroying them. `get(i)` gives indexed access, so the code iterates with `get(i)` and never pops, as the spec requires.
- `discard` must undo staged ops newest first. With `get(i)` we iterate backwards without needing a second structure.
- BFS needs O(1) enqueue and dequeue. A plain array would need O(n) shifting on every dequeue, and the circular buffer avoids that.

---

## 3. Stack (`Stack<T>`, `src/ds.h`, built on the dynamic array)

**What it is:** last in, first out.

**Where it's used:**
- **`view <commit>` and replaying a commit chain** (`replayChain`): walking up first parents yields the newest commit first. Pushing each one and then popping gives oldest first, which is the order the ops must be applied.
- **Merge:** the incoming branch's commits are pushed while walking up the chain, then popped to replay oldest first.
- **Iterative DFS** for the embed-cycle check and the "embed graph has no cycle" invariant (`DocGraph::findPath`, `findCycle`).
- **Commit ancestor stamping** for the common-ancestor (LCA) search, and the cascading free in reference counting (`release`).
- Freeing AVL subtrees iteratively.

**Why it's the best choice:**
- Reversing a sequence is exactly what a stack does.
- Writing DFS and the other traversals with an explicit stack instead of recursion means deep histories or long embed chains can never overflow the call stack. The spec also asks for an iterative DFS with an explicit stack.

---

## 4. Hash map (`HashMap<K,V,H>`, `src/ds.h`)

**What it is:** separate chaining, with new entries added at the end of a chain. When size/buckets goes above 0.75 the buckets double and every entry is reinserted. Integer keys use the spec's integer hash; strings use FNV-1a.

**Where it's used:**

| Map | Key → Value | Purpose |
|---|---|---|
| Path table (`paths`) | absolute path → explorer node | `open`, `cd`, link and embed resolution in O(1) |
| `files` | FileID → document | find a document from a posting or graph edge |
| `commits` | CommitID → commit | look up and free commits |
| LineID map (inside every `TextState`) | LineID → AVL node | an op finds its line in O(1) |
| Graph vertex index (`DocGraph::byFile`) | FileID → vertex | O(1) access to a document's adjacency lists |
| Exact sets (`StrSet`, `IdSet`) | word/shingle/id → flag | blocked words, the shingles of a document for `similar`, merge's touched set and remembered answers, visited sets in BFS/DFS |

**Why it's the best choice:**
- All of these are pure lookups by key with no ordering needed.
- A hash map gives O(1) expected time, against O(log n) for a balanced tree or O(n) for a list.
- The load factor is kept at 0.75 or below, which keeps chains short.
- Chaining makes deletion simple, which matters because documents, commits and lines are removed all the time.
- The LineID map is the key idea of the whole design. Ops refer to lines by LineID, never by line number, so on any branch a LineID finds its AVL node in O(1), and the tree then gives the line number in O(log n).

---

## 5. Bounded min-heap (`MinHeap<T>`, `src/ds.h`)

**What it is:** a binary heap capped at k items. Its root is the smallest of the k largest items seen so far.

**Where it's used:** `similar <k>`, to keep the k most similar document pairs while all pairs (up to 1,225) are scanned.

**Why it's the best choice:**
- A new pair only has to beat the root, which is the weakest of the current top k. Replacing the root and sifting down costs O(log k).
- The total is O(P² log k) instead of sorting all P² pairs at O(P² log P²).
- It also needs only O(k) memory.
- Ties use the visit number, so equal scores come out in a fixed order.

---

## 6. Stable sort (`stableSort`, merge sort, `src/ds.h`)

**Where it's used:**
- `ls` by name, modified time, size or extension, ascending or descending.
- `blocked`, which lists the blocked words alphabetically.
- Sorting prefix-search results by (FileID, LineID) before removing duplicates.
- The commit lists that `common` prints.

**Why it's the best choice:**
- The spec requires stability: two `.txt` files must keep their creation order when sorted by extension.
- Merge sort is stable and always O(n log n). Insertion sort is also stable but O(n²) in the worst case.
- Descending order flips the comparison rather than reversing the list, so ties still keep their original order.

---

## 7. N-ary tree (`Node`, explorer, `src/engine.h` / `engine_cmds.cpp`)

**What it is:** each node has a name, a type (folder or file), a parent pointer, and an array of children in creation order. File nodes point to their document.

**Where it's used:**
- The folder structure: `mkdir`, `cd`, `ls`, `pwd`, the breadcrumb prompt and `rm`.
- The recycle bin: `rm` detaches a whole subtree in one pointer change, and `restore` re-attaches it.

**Why it's the best choice:**
- A file system is a tree where a folder can have any number of children, so an N-ary tree models it directly.
- Parent pointers make `cd ..`, `pwd` and building a node's absolute path simple walks upward.
- Moving a folder with everything inside it to the bin is O(1) relinking. No copying is needed.
- The path table (a hash map) sits beside the tree, so path lookups are O(1) instead of walking down segment by segment.

---

## 8. Order-statistic AVL tree (`LineTree`, `src/avl.h`)

**What it is:** a self-balancing binary tree where the in-order sequence of nodes is the line order. Each node stores its LineID, text, author, height and subtree size. Operations are insert-after-node, erase, `select(k)` (the node at line k) and `rank(node)` (the line number of a node), all O(log N).

**Where it's used:** the text of every document, of merge's working copy, and of `view`'s replay.

**Why it's the best choice:**
- The editor needs both "go to line k" (for `edit 5`) and "which line number is this LineID now?" (for search results and blocklist warnings).
- An array is O(1) for line k, but inserting or deleting a line in the middle is O(N).
- A linked list makes insertion O(1) but finding line k O(N).
- The order-statistic AVL tree does all of these in O(log N), because subtree sizes let it count positions while descending.
- AVL balancing guarantees a height of about 1.44 log₂ N even when lines are always appended at the end, which would degrade an unbalanced tree into a linked list.
- There are no keys. Position is determined by where a node is inserted, which matches how documents work.
- Nodes are never copied during erase (the successor node is moved instead), so pointers in the LineID map stay valid.

---

## 9. Commit DAG with reference counting (`Commit`, `src/engine.h` / `engine_core.cpp`)

**What it is:** each commit has one parent, or two for a merge commit, plus a tick, a depth, its op queue, its Bloom filter and a reference count.

**Where it's used:**
- `save`, `log`, `view`, `fork`, `common`, `merge`.
- Freeing history when documents are permanently deleted.

**Why it's the best choice:**
- History with branching (fork) and joining (merge) is a directed acyclic graph by nature. A plain list can't represent a merge.
- **Storing ops, not snapshots,** keeps commits small and makes merges work. Ops use LineIDs, so they can be replayed on a branch whose line numbers differ.
- **Reference counting** (number of child commits plus document heads pointing at a commit) frees a commit exactly when nothing can reach it any more. The free cascades upward iteratively. A forked branch's history stays alive while either branch uses it.
- **Stamping for the LCA:** each traversal marks ancestors with a fresh number, so no reset pass over all commits is needed and the search is O(C).

---

## 10. B+ tree inverted index (`BPlusTree`, `src/bptree.*`)

**What it is:** one global tree that maps each word to a sorted posting list of (FileID, LineID). Leaves are linked left to right. The order is a compile-time constant (`BPTREE_ORDER = 4`) and is set to 3 during fuzz runs. Inserts split nodes; deletes borrow from or merge with a sibling.

**Where it's used:** `search <word>` and `search <prefix>*`. It is updated on save, merge and fork, and purged on emptybin.

**Why it's the best choice:**
- **Prefix search** (`pan*`) needs the keys in sorted order. A hash map can find exact words but cannot scan "all words starting with pan".
- In a B+ tree you descend once to the first key that is at least the prefix, then follow the leaf links. That costs O(log_m T + matches).
- All data lives in leaves, and internal nodes only guide the search. This makes the range scan a simple walk along a linked list of leaves.
- The tree stays balanced (all leaves at the same depth) under inserts and deletes, with each node at least half full. So search is O(log_m T) for T distinct words.

---

## 11. Bloom filter (`Bloom`, `src/bloom.h`)

**What it is:** a bit array with k hash positions per item, computed by double hashing as (h1 + i·h2) mod m. It answers "definitely absent" or "probably present".

**Where it's used:**
1. **Commit filters:** every commit has a 4 KB filter (k = 3) of the tokens in the document at that commit. `search` tests every document's head filter first and skips the B+ tree entirely if all reject. A merge commit's filter is the bitwise OR of both parents' filters. A fork shares its parent's filter.
2. **Similarity:** each document gets a filter of its shingles (m = 10n, k = 7) to estimate how much of A is contained in B.
3. **`fptest`:** measures the false-positive rate against the formula.

**Why it's the best choice:**
- A query costs O(k) and a filter uses a fixed small amount of memory, no matter how many words it holds.
- It never gives a false negative, so skipping a document whose filter says "absent" is always safe.
- A false positive only costs one extra B+ tree lookup, which is cheap.
- New commits copy the parent's filter and add new tokens, and merges OR two filters. Both operations are trivial on bit arrays.
- Deletions can't clear bits, but that only adds false positives, never wrong answers.

---

## 12. Counting Bloom filter (`CountingBloom`, `src/bloom.h`)

**What it is:** m counters (default 1,024) instead of bits, k = 3, each counter saturating at 15. An exact hash set of the blocked words sits behind it.

**Where it's used:** the blocklist: `block`, `unblock`, `blocked`, the `warning: line N contains blocked word` messages, and the `blocked` count in the status line.

**Why it's the best choice:**
- Words can be unblocked. A plain Bloom filter can't delete: clearing spam's bits would also clear bits that scam shares, and scam would wrongly stop being blocked. Counters can be decremented safely.
- Every token of every edited line is checked, and almost all tokens are not blocked. If any counter is 0, the answer is "not blocked" in O(k) without touching the hash set. The `exact lookups avoided` count shows how often this happens.
- A counter that reaches 15 is never decremented, so saturation can leave stale positives but never false negatives. The exact set always makes the final decision.

---

## 13. Link graph and embed graph (`DocGraph`, `src/graph.h`)

**What it is:** a directed graph with one vertex per live document. Each vertex has two dynamic-array adjacency lists, outgoing and incoming, of (FileID, count) edges. It also keeps an unresolved list for links to documents that don't exist yet. The same class is used twice: once for `[[links]]` and once for `{{embed:...}}`.

**Where it's used:**
- `backlinks` (the incoming list), `related <h>` (BFS along outgoing edges with the ring queue), `broken` (the unresolved lists) and `orphans` (empty incoming lists).
- The embed cycle check: iterative DFS before `embed`, and again on `save` and `merge`.
- `show` expands embeds.

**Why it's the best choice:**
- **Adjacency lists, not an adjacency matrix:** documents link to only a few others, so the graph is sparse. Lists use O(V + E) memory and visit only real edges, giving BFS and DFS in O(V + E).
- **Keeping both directions:** `backlinks` is just the incoming list, O(number of backlinks), with no scan of every document.
- **Counts on edges:** a document can link to the same target several times. The edge disappears only when the last link is removed.
- **Unresolved lists:** a link to a missing document is remembered and becomes a real edge as soon as that document is created or restored.
- **DFS for cycles:** an embed u → v is safe only if v cannot already reach u. A DFS from v answers that in O(V + E).

---

## 14. How the structures work together (one `save`)

1. The document's staging queue (ring queue) becomes the new commit's op queue (commit DAG). The parent's reference count goes up.
2. The new commit's Bloom filter starts as a copy of the parent's and adds the tokens of inserted and edited lines.
3. Each op updates the B+ tree. An insert adds postings, a delete removes them, and an edit changes only the words that differ.
4. Each op's `[[links]]` and `{{embed}}` changes update the link and embed graphs. A new embed edge is checked with DFS first, and if it would form a cycle the whole save is rejected.
5. The AVL tree and LineID map already hold the new text, because edits apply immediately.

`check on` verifies after every command that all of these still agree. `fuzz` throws thousands of random commands at the program to prove it.
