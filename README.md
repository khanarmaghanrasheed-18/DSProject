# PaperTrail

A collaborative document explorer with version control. It's written in C++17 with manual memory management. It uses no STL containers, STL algorithms or smart pointers. The only headers are:

- `<string>`, `<iostream>` and `<fstream>`: allowed by the specification and the TA.
- `<cstdlib>`: `malloc`/`free` in the allocation tracker, which the TA permitted.
- `<new>`: required by the global `operator new`/`operator delete` overrides.

`e^x` for the `fptest` formula and all number formatting are hand-written.

## Build

```
make            # builds ./papertrail  (g++ -std=c++17 -Wall -Wextra -O2)
make unit       # builds ./unit_tests  (unit tests of the foundations)
```

You can also build without make:

```
g++ -std=c++17 -Wall -Wextra -O2 src/*.cpp -o papertrail
g++ -std=c++17 -Wall -Wextra -O2 tests/unit_tests.cpp src/bptree.cpp -o unit_tests
```

## Run

```
./papertrail                 # interactive
./papertrail tests/t2_history.txt   # run a script, then the allocation report
```

Inside the program:

- `run <file>` runs a script and returns to the prompt.
- `check on` / `check off` turns the invariant checker on and off.
- `fuzz <seed> <count>` runs the seeded fuzzer. It writes `fuzz_<seed>.txt`, which `run` or `papertrail` can replay.

## Source layout

| File | Contents |
|---|---|
| `src/ds.h` | dynamic array, ring queue, stack, hash map (chaining, rehash above 0.75), bounded min-heap, stable merge sort, FNV-1a, djb2, integer hash, tokenizer |
| `src/avl.h` | order-statistic AVL tree (insert after a node, erase, select, rank) and the LineID map |
| `src/bptree.*` | B+ tree inverted index (splits, borrow, merge, leaf range scan) |
| `src/bloom.h` | Bloom filter and counting Bloom filter (double hashing) |
| `src/graph.h` | link/embed graph: in and out adjacency lists with counts, unresolved lists, iterative DFS |
| `src/tracker.*` | allocation tracker (global `operator new` / `operator delete` overrides) |
| `src/engine_core.cpp` | dispatch, explorer tree, paths, commits and reference counting, ops, derived-structure updates, `as` commands |
| `src/engine_cmds.cpp` | explorer, recycle bin, show, save, discard, log, view, fork, common, search, graph queries, blocklist |
| `src/engine_merge.cpp` | merge with conflict resolution |
| `src/engine_tools.cpp` | similarity checker, `fptest`, invariant checker, fuzzer, `run` |
| `tests/` | test scripts (`t1`..`t8`), unit tests |

## Decisions where the specification is silent

The rule we used: take the simplest choice that contradicts nothing in the specification.

- **Output text**
  - `unblock w` prints `unblocked w`.
  - `mkdir`, `star`, `unstar` and `open` print nothing on success.
  - Counts are singular for 1: `1 line`, `1 op`, `1 item`, `1 document`, `1 match`.
  - `props` prints `extension: (none)` for a name without an extension.
  - `ls` prints one entry per line: `* name N lines S B t=T` for starred files, `name/` for folders, and `name N lines S B t=T` for other files.
- **Restore**
  - Taken name, original folder available: `restored <path> (<name> was taken)`.
  - Folder not available but the name is free: `(its folder <path> is not available)`.
  - Both: the wording from the specification.
- **`common`** lists the commits that are ahead, newest commit ID first. With none it prints `is 0 commits ahead`.
- **`log`** prints ` authors ...` with the authors of a commit's ops. For a delete op this is the author who deleted. A merge commit that applied nothing has no authors part.
- **`show` status line**
  - `links out` and `backlinks` count distinct documents.
  - Unresolved links are not counted.
- **Embeds in `show`**
  - Every `{{embed:...}}` in a line is expanded, in order.
  - The working text of the embedded document is shown.
  - A missing target shows nothing.
- **`open <path>`** accepts a path. The current folder becomes the document's folder, so the breadcrumb stays consistent.
- **`rm` of the open document or the current folder** closes the document. It also moves the current folder to the removed item's parent. `rm` of a folder is refused if any document inside has staged changes.
- **Merge**
  - Errors name the target first when both documents have staged changes.
  - After a remembered `keep`, later ops on that line count as kept.
  - After a remembered `take`, later ops on that line apply where possible, otherwise they are skipped.
  - At end of input during a merge prompt, it prints `merge aborted, nothing changed`.
- **Blocklist**
  - A line containing a blocked word repeatedly gets one warning per distinct word.
  - Only add/insert/edit/merge warnings count towards `exact lookups avoided`. The `show` status line does not.
- **Embed cycles on fork or restore**
  - The specification only covers `embed`, `save` and `merge`.
  - Fork and restore can also close an embed cycle, through unresolved embeds that become resolved.
  - Those are refused with `error: fork rejected, it would create an embed cycle` (or `restore rejected`) plus the cycle line. This keeps the invariant that the embed graph is acyclic.
- **Fuzz replay**
  - The fuzzer starts from an empty engine (clock reset).
  - It writes `bporder 3` and `check on` as the first two lines of `fuzz_<seed>.txt`.
  - `papertrail fuzz_<seed>.txt` therefore replays the identical run with the same ticks.
  - `bporder <m>` is the one extra command. It rebuilds the index with B+ tree order m.
- **Names**
  - `.` and `..` are rejected as names.
  - A link or embed target is a valid name or an absolute path whose segments are valid names. Anything else is plain text.
- **Allocation counts** start at the beginning of `main()`. Runtime allocations made before `main` are not ours.
- **B+ tree** default order is `BPTREE_ORDER = 4` (`src/bptree.h`). A leaf splits into floor(n/2) keys on the left and the rest on the right, as in the worked example.
