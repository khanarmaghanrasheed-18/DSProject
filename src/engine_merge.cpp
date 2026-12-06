// engine_merge.cpp - merge with conflict resolution (Section 5.6).
// The incoming branch's ops are replayed oldest-first on a working copy of
// the target's text; aborting or failing simply frees the copy.
#include <iostream>
#include "engine.h"

namespace {
struct TouchInfo {
    bool deleted;
    unsigned long long prev;  // prevLineID of the target's DeleteLine
};
struct MergeCounts {
    int applied = 0, skipped = 0, kept = 0, noted = 0;
};
}  // namespace

void Engine::cmdMerge(const std::string& incName, const std::string& tgtName) {
    Doc* inc = resolveDoc(incName, true);
    if (!inc) return;
    Doc* tgt = resolveDoc(tgtName, true);
    if (!tgt) return;
    if (inc == tgt) { err("a document cannot be merged into itself"); return; }
    if (tgt->staged.size() > 0) { err(tgt->node->name + " has staged changes; save or discard first"); return; }
    if (inc->staged.size() > 0) { err(inc->node->name + " has staged changes; save or discard first"); return; }

    // LCA, with stampA = ancestors of the incoming head, stampB = of the target head.
    DynArray<Commit*> la, lb;
    stampAncestors(inc->head, true, &la);
    unsigned long long sInc = stampCounter;
    stampAncestors(tgt->head, false, &lb);
    unsigned long long sTgt = stampCounter;
    Commit* lca = nullptr;
    for (int i = 0; i < lb.size(); i++) {
        Commit* c = lb[i];
        if (c->stampA != sInc) continue;
        if (!lca || c->depth > lca->depth || (c->depth == lca->depth && c->id < lca->id)) lca = c;
    }
    if (!lca) { err(inc->node->name + " and " + tgt->node->name + " share no common ancestor"); return; }
    if (inc->head->stampB == sTgt) { *out << "already up to date\n"; return; }

    // Incoming ops: first-parent chain until an ancestor of the target head,
    // pushed on a stack so they replay oldest-first.
    Stack<Commit*> incoming;
    for (Commit* c = inc->head; c && c->stampB != sTgt; c = c->p1) incoming.push(c);
    // Target touched set: LineIDs edited or deleted on the target since it
    // diverged (first-parent chain until an ancestor of the incoming head).
    HashMap<unsigned long long, TouchInfo, IdHash> touched;
    for (Commit* c = tgt->head; c && c->stampA != sInc; c = c->p1)
        for (int i = c->ops.size() - 1; i >= 0; i--) {
            const Op& op = c->ops.get(i);
            if (op.type == OP_INSERT) continue;
            if (touched.has(op.line)) continue;  // newest information wins
            TouchInfo ti = {op.type == OP_DELETE, op.anchor};
            touched.put(op.line, ti);
        }

    TextState work;
    work.copyFrom(tgt->text);
    RingQueue<Op> applied;
    IdSet answers;  // LineID -> 1 keep, 2 take
    MergeCounts mc;
    bool aborted = false;

    // Re-inserts a line the target deleted, after the DeleteLine's prevLineID
    // (or at the end if that line is gone).
    auto reinsert = [&](const Op& in) {
        TouchInfo* ti = touched.find(in.line);
        unsigned long long prev = ti ? ti->prev : 0;
        LineNode* anchor = nullptr;
        bool atEnd = false;
        if (prev != 0) {
            anchor = work.find(prev);
            if (!anchor) atEnd = true;
        }
        if (atEnd) anchor = work.tree.last();
        Op rec;
        rec.type = OP_INSERT;
        rec.line = in.line;
        rec.anchor = anchor ? anchor->id : 0;
        rec.newText = in.newText;
        rec.author = in.author;
        work.insertAfterNode(rec.line, anchor, rec.newText, rec.author);
        applied.push(rec);
        mc.applied++;
        warnBlocked(work, rec.line, rec.newText);
    };
    auto applyEdit = [&](const Op& in, LineNode* n) {
        Op rec;
        rec.type = OP_EDIT;
        rec.line = in.line;
        rec.anchor = 0;
        rec.oldText = n->text;  // old text taken from the working copy
        rec.oldAuthor = n->author;
        rec.newText = in.newText;
        rec.author = in.author;
        n->text = in.newText;
        n->author = in.author;
        applied.push(rec);
        mc.applied++;
        warnBlocked(work, rec.line, rec.newText);
    };
    auto applyDelete = [&](const Op& in, LineNode* n) {
        Op rec;
        rec.type = OP_DELETE;
        rec.line = in.line;
        LineNode* pv = LineTree::prev(n);
        rec.anchor = pv ? pv->id : 0;
        rec.oldText = n->text;
        rec.oldAuthor = n->author;
        rec.author = in.author;
        work.erase(in.line);
        applied.push(rec);
        mc.applied++;
    };
    // Prints both versions and reads keep / take / abort. Returns 1 keep,
    // 2 take, 0 abort.
    auto ask = [&](unsigned long long line, const char* kind, const std::string& curText, bool curDeleted,
                   const std::string& incText, bool incDeleted) -> int {
        *out << "conflict on L" << line << " (" << kind << ")\n";
        *out << "current : " << (curDeleted ? std::string("(deleted)") : "\"" + curText + "\"") << "\n";
        *out << "incoming: " << (incDeleted ? std::string("(deleted)") : "\"" + incText + "\"") << "\n";
        *out << "choose keep or take (or abort): " << std::flush;
        for (;;) {
            std::string a;
            if (!readAnswer(a)) {
                *out << "\n";  // input ended at the prompt: the merge is aborted
                return 0;
            }
            if (a == "keep") return 1;
            if (a == "take") return 2;
            if (a == "abort") return 0;
            *out << "choose keep, take or abort: " << std::flush;
        }
    };

    while (!incoming.empty() && !aborted) {
        Commit* c = incoming.pop();
        for (int i = 0; i < c->ops.size() && !aborted; i++) {
            const Op& in = c->ops.get(i);  // iterate with get(i), never pop
            LineNode* n = work.find(in.line);
            if (in.type == OP_INSERT) {
                if (n) { mc.skipped++; continue; }
                LineNode* anchor = nullptr;
                bool note = false;
                if (in.anchor != 0) {
                    anchor = work.find(in.anchor);
                    if (!anchor) {
                        note = true;
                        anchor = work.tree.last();
                    }
                }
                Op rec = in;
                rec.anchor = anchor ? anchor->id : 0;
                work.insertAfterNode(rec.line, anchor, rec.newText, rec.author);
                applied.push(rec);
                mc.applied++;
                if (note) {
                    mc.noted++;
                    *out << "note: L" << in.line << " appended at the end because its anchor L" << in.anchor
                         << " no longer exists\n";
                }
                warnBlocked(work, rec.line, rec.newText);
                continue;
            }
            int* remembered = answers.find(in.line);
            if (remembered) {
                // later ops on this line follow the earlier answer without asking
                if (*remembered == 1) { mc.kept++; continue; }
                if (in.type == OP_DELETE) {
                    if (n) applyDelete(in, n);
                    else mc.skipped++;
                } else {
                    if (!n) reinsert(in);
                    else if (n->text == in.newText) mc.skipped++;
                    else applyEdit(in, n);
                }
                continue;
            }
            bool isTouched = touched.has(in.line);
            if (in.type == OP_DELETE) {
                if (!n) { mc.skipped++; continue; }
                if (!isTouched) { applyDelete(in, n); continue; }
                int a = ask(in.line, "delete vs edit", n->text, false, "", true);
                if (a == 0) { aborted = true; break; }
                answers.put(in.line, a);
                if (a == 1) mc.kept++;
                else applyDelete(in, n);
                continue;
            }
            // EditLine
            if (n && n->text == in.newText) { mc.skipped++; continue; }
            if (!n) {
                if (!isTouched) { mc.skipped++; continue; }
                int a = ask(in.line, "edit vs delete", "", true, in.newText, false);
                if (a == 0) { aborted = true; break; }
                answers.put(in.line, a);
                if (a == 1) mc.kept++;
                else reinsert(in);
                continue;
            }
            if (!isTouched) { applyEdit(in, n); continue; }
            int a = ask(in.line, "edit vs edit", n->text, false, in.newText, false);
            if (a == 0) { aborted = true; break; }
            answers.put(in.line, a);
            if (a == 1) mc.kept++;
            else applyEdit(in, n);
        }
    }
    if (aborted) { *out << "merge aborted, nothing changed\n"; return; }
    if (work.lines() > MAX_LINES) { err("merge would exceed 5000 lines; nothing changed"); return; }
    std::string cycle;
    if (!updateDerived(tgt, applied, cycle)) {
        err("merge rejected, it would create an embed cycle");
        *out << "  " << cycle << "\n";
        return;
    }
    tgt->text.swapWith(work);
    // Merge commit: parent1 = old target head, parent2 = incoming head; its
    // filter is the OR of both parents plus the tokens of the applied ops.
    Commit* mcm = makeCommit(tgt->head, inc->head);
    mcm->ops.swapWith(applied);
    for (int i = 0; i < mcm->ops.size(); i++) addTokensToBloom(mcm->bloom, mcm->ops.get(i));
    setHead(tgt, mcm);
    tgt->modTick = tick;
    *out << "merged " << inc->node->name << " into " << tgt->node->name << " as c" << mcm->id << ": " << mc.applied
         << " applied, " << mc.skipped << " skipped, " << mc.kept << " kept, " << mc.noted << " noted\n";
}
