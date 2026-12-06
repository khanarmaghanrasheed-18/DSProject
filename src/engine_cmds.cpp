// engine_cmds.cpp - explorer, document, history, search, graph and
// blocklist commands.
#include <iostream>
#include "engine.h"

static std::string plural(long n, const char* one, const char* many) {
    return std::to_string(n) + " " + (n == 1 ? one : many);
}
static bool parseNum(const std::string& s, long& v) {
    if (s.empty() || s.size() > 9) return false;
    v = 0;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] < '0' || s[i] > '9') return false;
        v = v * 10 + (s[i] - '0');
    }
    return true;
}
static std::string extensionOf(const std::string& name) {
    size_t d = name.rfind('.');
    if (d == std::string::npos) return "";
    return name.substr(d + 1);
}

// ------------------------------------------------------------ navigation
void Engine::cmdPwd() { *out << pathOf(cwd) << "\n"; }

void Engine::cmdCd(const std::string& p) {
    int st;
    Node* n = resolve(p, st);
    if (st == 2) { err("already at the root"); return; }
    if (!n) { err(p + " does not exist"); return; }
    if (!n->folder) { err(p + " is not a folder"); return; }
    cwd = n;
    cur = nullptr;  // closes the document without saving or discarding
}

struct LsEntry {
    Node* node;
    std::string name;
    std::string ext;
    long size;
    unsigned long long mod;
};
static int g_lsKey = 0;  // 0 name, 1 modified, 2 size, 3 ext
static bool g_lsDesc = false;
static int lsCompare(const LsEntry& a, const LsEntry& b) {
    switch (g_lsKey) {
        case 1: return a.mod < b.mod ? -1 : a.mod > b.mod ? 1 : 0;
        case 2: return a.size < b.size ? -1 : a.size > b.size ? 1 : 0;
        case 3: return compareNoCase(a.ext, b.ext);
        default: return compareNoCase(a.name, b.name);
    }
}
// Descending reverses the comparison, not the list, so ties keep their order.
static bool lsLess(const LsEntry& a, const LsEntry& b) {
    int c = lsCompare(a, b);
    return g_lsDesc ? c > 0 : c < 0;
}
static bool nameLess(const LsEntry& a, const LsEntry& b) { return compareNoCase(a.name, b.name) < 0; }

void Engine::cmdLs(const DynArray<std::string>& a) {
    int key = 0;
    bool desc = false;
    int i = 0;
    if (i < a.size()) {
        if (a[i] == "name") { key = 0; i++; }
        else if (a[i] == "modified") { key = 1; i++; }
        else if (a[i] == "size") { key = 2; i++; }
        else if (a[i] == "ext") { key = 3; i++; }
    }
    if (i < a.size()) {
        if (a[i] == "asc") { desc = false; i++; }
        else if (a[i] == "desc") { desc = true; i++; }
    }
    if (i != a.size()) { err("usage: ls [name|modified|size|ext] [asc|desc]"); return; }
    DynArray<LsEntry> starred, folders, others;
    for (int k = 0; k < cwd->kids.size(); k++) {
        Node* n = cwd->kids[k];
        LsEntry e;
        e.node = n;
        e.name = n->name;
        e.ext = n->folder ? "" : extensionOf(n->name);
        e.size = n->folder ? 0 : docSize(n->doc);
        e.mod = n->folder ? 0 : n->doc->modTick;
        if (n->folder) folders.push(e);
        else if (n->doc->starred) starred.push(e);
        else others.push(e);
    }
    g_lsKey = key;
    g_lsDesc = desc;
    stableSort(starred, lsLess);
    stableSort(others, lsLess);
    stableSort(folders, nameLess);
    for (int k = 0; k < starred.size(); k++) {
        Doc* d = starred[k].node->doc;
        *out << "* " << starred[k].name << " " << plural(d->text.lines(), "line", "lines") << " " << starred[k].size
             << " B t=" << d->modTick << "\n";
    }
    for (int k = 0; k < folders.size(); k++) *out << folders[k].name << "/\n";
    for (int k = 0; k < others.size(); k++) {
        Doc* d = others[k].node->doc;
        *out << others[k].name << " " << plural(d->text.lines(), "line", "lines") << " " << others[k].size
             << " B t=" << d->modTick << "\n";
    }
}

void Engine::cmdMkdir(const std::string& name) {
    if (!validName(name)) { err("invalid name \"" + name + "\""); return; }
    if (findChild(cwd, name)) { err(name + " already exists in " + pathOf(cwd)); return; }
    Node* n = new Node;
    n->name = name;
    n->folder = true;
    n->parent = cwd;
    n->doc = nullptr;
    cwd->kids.push(n);
    paths.put(pathOf(n), n);
}

void Engine::cmdNew(const std::string& name) {
    if (!validName(name)) { err("invalid name \"" + name + "\""); return; }
    if (findChild(cwd, name)) { err(name + " already exists in " + pathOf(cwd)); return; }
    if (docs.size() >= MAX_DOCS) { err("limit of 50 documents reached"); return; }
    Commit* rootCommit = makeCommit(nullptr, nullptr);  // no ops, depth 0
    Doc* d = createDoc(cwd, name, rootCommit);
    resolvePending(pathOf(d->node), d->fileId);
    *out << "created " << name << " (F" << d->fileId << ")\n";
}

void Engine::cmdOpen(const std::string& name) {
    Doc* d = resolveDoc(name, true);
    if (!d) return;
    cwd = d->node->parent;
    cur = d;
}

void Engine::cmdStar(const std::string& name, bool on) {
    int st;
    Node* n = resolve(name, st);
    if (!n) { err(name + " does not exist"); return; }
    if (n->folder) { err("only files can be starred"); return; }
    if (on && n->doc->starred) { err(name + " is already starred"); return; }
    if (!on && !n->doc->starred) { err(name + " is not starred"); return; }
    n->doc->starred = on;
}

void Engine::cmdProps(const std::string& name) {
    int st;
    Node* n = resolve(name, st);
    if (!n) { err(name + " does not exist"); return; }
    if (n->folder) { err("only files have properties"); return; }
    Doc* d = n->doc;
    std::string ext = extensionOf(n->name);
    *out << "name: " << n->name << "\n";
    *out << "extension: " << (ext.empty() ? std::string("(none)") : "." + ext) << "\n";
    *out << "lines: " << d->text.lines() << "\n";
    *out << "size: " << docSize(d) << " bytes\n";
    *out << "last modified: t=" << d->modTick << "\n";
    *out << "starred: " << (d->starred ? "yes" : "no") << "\n";
}

// ------------------------------------------------------------ recycle bin
void Engine::cmdRm(const std::string& name) {
    int st;
    Node* n = resolve(name, st);
    if (!n) { err(name + " does not exist"); return; }
    if (!n->parent) { err("the root cannot be removed"); return; }
    DynArray<Doc*> inside;
    collectDocs(n, inside);
    for (int i = 0; i < inside.size(); i++)
        if (inside[i]->staged.size() > 0) {
            err(inside[i]->node->name + " has staged changes; save or discard first");
            return;
        }
    for (int i = 0; i < inside.size(); i++) {
        if (cur == inside[i]) cur = nullptr;
        unresolveDoc(inside[i]);
    }
    for (Node* x = cwd; x; x = x->parent)
        if (x == n) {
            cwd = n->parent;
            break;
        }
    BinItem it;
    it.number = nextBin++;
    it.node = n;
    it.origFolder = pathOf(n->parent);
    it.origName = n->name;
    unregisterSubtree(n);
    Node* par = n->parent;
    for (int i = 0; i < par->kids.size(); i++)
        if (par->kids[i] == n) {
            par->kids.removeAt(i);
            break;
        }
    n->parent = nullptr;
    bin.push(it);
    *out << "moved " << it.origName << (n->folder ? "/" : "") << " to the recycle bin as item " << it.number << "\n";
}

void Engine::cmdBin() {
    if (bin.size() == 0) { *out << "the bin is empty\n"; return; }
    for (int i = 0; i < bin.size(); i++) {
        const BinItem& b = bin[i];
        *out << b.number << " " << b.origName << (b.node->folder ? "/" : "") << " from " << b.origFolder;
        if (b.node->folder) *out << " (" << plural(docCountIn(b.node), "document", "documents") << ")";
        *out << "\n";
    }
}

void Engine::cmdRestore(const std::string& arg) {
    long num;
    int at = -1;
    if (parseNum(arg, num))
        for (int i = 0; i < bin.size(); i++)
            if (bin[i].number == num) at = i;
    if (at < 0) { err("the bin has no item " + arg); return; }
    BinItem it = bin[at];
    Node* n = it.node;
    Node** fp = paths.find(it.origFolder);
    bool folderOk = fp && (*fp)->folder;
    Node* folder = folderOk ? *fp : root;
    std::string name = uniqueName(folder, it.origName);
    bool taken = name != it.origName;
    DynArray<Doc*> inside;
    collectDocs(n, inside);
    if (docs.size() > MAX_DOCS) { err("limit of 50 documents reached"); return; }
    // Try the restore; roll back if it would close an embed cycle.
    DocGraph savedLinks, savedEmbeds;
    savedLinks.copyFrom(links);
    savedEmbeds.copyFrom(embeds);
    n->name = name;
    n->parent = folder;
    folder->kids.push(n);
    registerSubtree(n);
    for (int i = 0; i < inside.size(); i++) rescanDocRefs(inside[i]);
    for (int i = 0; i < inside.size(); i++) resolvePending(pathOf(inside[i]->node), inside[i]->fileId);
    DynArray<unsigned long long> cyc;
    if (embeds.findCycle(cyc)) {
        std::string cs = cycleString(cyc);
        unregisterSubtree(n);
        folder->kids.pop();
        n->parent = nullptr;
        n->name = it.origName;
        links.swapWith(savedLinks);
        embeds.swapWith(savedEmbeds);
        err("restore rejected, it would create an embed cycle");
        *out << "  " << cs << "\n";
        return;
    }
    bin.removeAt(at);
    std::string p = pathOf(n);
    *out << "restored " << p;
    if (!folderOk && taken) *out << " (its folder is not available; " << it.origName << " was taken)";
    else if (!folderOk) *out << " (its folder " << it.origFolder << " is not available)";
    else if (taken) *out << " (" << it.origName << " was taken)";
    *out << "\n";
}

static void freeNodes(Node* n) {
    for (int i = 0; i < n->kids.size(); i++) freeNodes(n->kids[i]);
    delete n;
}

void Engine::cmdEmptyBin() {
    int items = bin.size();
    IdSet gone;
    DynArray<Doc*> all;
    for (int i = 0; i < bin.size(); i++) collectDocs(bin[i].node, all);
    for (int i = 0; i < all.size(); i++) gone.put(all[i]->fileId, 1);
    index->purgeFiles(gone);  // scan along the leaf links
    for (int i = 0; i < all.size(); i++) destroyDoc(all[i]);
    for (int i = 0; i < bin.size(); i++) freeNodes(bin[i].node);
    bin.clear();
    *out << "emptied the bin: " << plural(items, "item", "items") << " deleted permanently, "
         << plural(all.size(), "document", "documents") << " freed\n";
}

// ------------------------------------------------------------ show, authors
void Engine::showLines(Doc* d, int depth, DynArray<unsigned long long>& expanding) {
    std::string indent((size_t)(4 * depth), ' ');
    std::string folder = pathOf(d->node->parent);
    int ln = 0;
    for (LineNode* x = d->text.tree.first(); x; x = LineTree::next(x)) {
        ln++;
        if (depth == 0) *out << ln << " [" << x->author << "] " << x->text << "\n";
        else *out << indent << "[" << x->author << "] " << x->text << "\n";
        DynArray<RefTok> refs;
        scanRefs(x->text, folder, refs);
        for (int i = 0; i < refs.size(); i++) {
            if (!refs[i].embed) continue;
            if (depth + 1 > 8) continue;  // nesting limited to 8 levels
            unsigned long long t = liveDocAt(refs[i].path);
            if (!t) continue;
            bool busy = false;
            for (int j = 0; j < expanding.size(); j++)
                if (expanding[j] == t) busy = true;
            if (busy) {
                *out << std::string((size_t)(4 * (depth + 1)), ' ') << "[embed cycle skipped]\n";
                continue;
            }
            expanding.push(t);
            showLines(*files.find(t), depth + 1, expanding);
            expanding.pop();
        }
    }
}

void Engine::cmdShow() {
    if (!cur) { err("no document is open"); return; }
    DynArray<unsigned long long> expanding;
    expanding.push(cur->fileId);
    showLines(cur, 0, expanding);
    Vertex* v = links.get(cur->fileId);
    int outN = v ? v->out.size() : 0;
    int inN = v ? v->in.size() : 0;
    *out << cur->node->name << " | head c" << cur->head->id << " | " << plural(cur->text.lines(), "line", "lines")
         << " | staged " << cur->staged.size() << " | links out " << outN << " | backlinks " << inN << " | blocked "
         << blockedLines(cur) << "\n";
}

void Engine::cmdAuthors() {
    if (!cur) { err("no document is open"); return; }
    DynArray<std::string> names;
    DynArray<int> counts;
    StrSet pos;  // author -> index in names
    for (LineNode* x = cur->text.tree.first(); x; x = LineTree::next(x)) {
        int* p = pos.find(x->author);
        if (p) counts[*p]++;
        else {
            pos.put(x->author, names.size());
            names.push(x->author);
            counts.push(1);
        }
    }
    for (int i = 0; i < names.size(); i++) *out << names[i] << " " << plural(counts[i], "line", "lines") << "\n";
}

// ------------------------------------------------------------ save, discard, history
void Engine::cmdSave() {
    if (!cur) { err("no document is open"); return; }
    if (cur->staged.size() == 0) { *out << "nothing to save\n"; return; }
    std::string cycle;
    if (!updateDerived(cur, cur->staged, cycle)) {
        err("save rejected, it would create an embed cycle");
        *out << "  " << cycle << "\n";
        return;
    }
    Commit* c = makeCommit(cur->head, nullptr);
    c->ops.swapWith(cur->staged);  // the staged queue becomes the commit's ops
    for (int i = 0; i < c->ops.size(); i++) addTokensToBloom(c->bloom, c->ops.get(i));
    setHead(cur, c);
    cur->modTick = tick;
    *out << "saved c" << c->id << " (" << plural(c->ops.size(), "op", "ops") << ")\n";
}

void Engine::cmdDiscard() {
    if (!cur) { err("no document is open"); return; }
    int n = cur->staged.size();
    if (n == 0) { *out << "nothing to discard\n"; return; }
    for (int i = n - 1; i >= 0; i--) applyInverse(cur->text, cur->staged.get(i));
    cur->staged.clear();
    *out << "discarded " << plural(n, "staged op", "staged ops") << "\n";
}

void Engine::cmdLog() {
    if (!cur) { err("no document is open"); return; }
    for (Commit* c = cur->head; c; c = c->p1) {
        *out << "c" << c->id << " t=" << c->tick << " depth " << c->depth;
        if (!c->p1) {
            *out << " root\n";
            continue;
        }
        *out << " ops " << c->ops.size();
        if (c->p2) *out << " merges c" << c->p2->id;
        DynArray<std::string> au;
        for (int i = 0; i < c->ops.size(); i++) {
            const std::string& a = c->ops.get(i).author;
            bool seen = false;
            for (int j = 0; j < au.size() && !seen; j++) seen = au[j] == a;
            if (!seen) au.push(a);
        }
        if (au.size() > 0) {
            *out << " authors ";
            for (int j = 0; j < au.size(); j++) *out << (j ? ", " : "") << au[j];
        }
        *out << "\n";
    }
}

void Engine::cmdView(const std::string& cs) {
    if (!cur) { err("no document is open"); return; }
    Commit* target = nullptr;
    for (Commit* c = cur->head; c; c = c->p1)
        if ("c" + std::to_string(c->id) == cs) target = c;
    if (!target) { err(cs + " is not in the first-parent history of " + cur->node->name); return; }
    TextState t;
    replayChain(target, t);
    *out << "view " << cs << " (read-only, " << plural(t.lines(), "line", "lines") << ")\n";
    int ln = 0;
    for (LineNode* x = t.tree.first(); x; x = LineTree::next(x)) *out << ++ln << " [" << x->author << "] " << x->text << "\n";
}

// ------------------------------------------------------------ fork, common
void Engine::cmdFork(const std::string& srcName, const std::string& name) {
    Doc* src = resolveDoc(srcName, true);
    if (!src) return;
    if (src->staged.size() > 0) { err(src->node->name + " has staged changes; save or discard first"); return; }
    Node* folder = src->node->parent;
    if (!validName(name)) { err("invalid name \"" + name + "\""); return; }
    if (findChild(folder, name)) { err(name + " already exists in " + pathOf(folder)); return; }
    if (docs.size() >= MAX_DOCS) { err("limit of 50 documents reached"); return; }
    DocGraph savedLinks, savedEmbeds;
    savedLinks.copyFrom(links);
    savedEmbeds.copyFrom(embeds);
    Doc* d = createDoc(folder, name, src->head);
    d->text.copyFrom(src->text);  // deep copy, same LineIDs
    // copy graph edges and unresolved entries of the source
    DocGraph* gs[2] = {&links, &embeds};
    for (int g = 0; g < 2; g++) {
        Vertex* sv = gs[g]->get(src->fileId);
        if (!sv) continue;
        DynArray<Edge> outs = sv->out;
        DynArray<Unresolved> un = sv->unres;
        for (int i = 0; i < outs.size(); i++) gs[g]->bumpEdge(d->fileId, outs[i].other, outs[i].count);
        for (int i = 0; i < un.size(); i++) gs[g]->bumpUnresolved(d->fileId, un[i].path, un[i].count);
    }
    resolvePending(pathOf(d->node), d->fileId);
    DynArray<unsigned long long> cyc;
    if (embeds.findCycle(cyc)) {
        std::string cs = cycleString(cyc);
        paths.erase(pathOf(d->node));
        folder->kids.pop();
        Node* nn = d->node;
        destroyDoc(d);
        delete nn;
        links.swapWith(savedLinks);
        embeds.swapWith(savedEmbeds);
        err("fork rejected, it would create an embed cycle");
        *out << "  " << cs << "\n";
        return;
    }
    index->copyFile(src->fileId, d->fileId);
    *out << "created " << name << " (F" << d->fileId << ") as a fork of " << src->node->name << " at c" << d->head->id
         << "\n";
}

static bool commitIdGreater(Commit* const& a, Commit* const& b) { return a->id > b->id; }

void Engine::cmdCommon(const std::string& an, const std::string& bn) {
    Doc* a = resolveDoc(an, true);
    if (!a) return;
    Doc* b = resolveDoc(bn, true);
    if (!b) return;
    DynArray<Commit*> la, lb;
    stampAncestors(a->head, true, &la);
    unsigned long long sa = stampCounter;
    stampAncestors(b->head, false, &lb);
    unsigned long long sb = stampCounter;
    Commit* best = nullptr;
    for (int i = 0; i < lb.size(); i++) {
        Commit* c = lb[i];
        if (c->stampA != sa) continue;
        if (!best || c->depth > best->depth || (c->depth == best->depth && c->id < best->id)) best = c;
    }
    if (!best) { err(a->node->name + " and " + b->node->name + " share no common ancestor"); return; }
    *out << "common ancestor: c" << best->id << " (depth " << best->depth << ")\n";
    DynArray<Commit*> aheadA, aheadB;
    for (int i = 0; i < la.size(); i++)
        if (la[i]->stampB != sb) aheadA.push(la[i]);
    for (int i = 0; i < lb.size(); i++)
        if (lb[i]->stampA != sa) aheadB.push(lb[i]);
    stableSort(aheadA, commitIdGreater);
    stableSort(aheadB, commitIdGreater);
    for (int s = 0; s < 2; s++) {
        DynArray<Commit*>& L = s == 0 ? aheadA : aheadB;
        *out << (s == 0 ? a : b)->node->name << " is " << plural(L.size(), "commit", "commits") << " ahead";
        if (L.size() > 0) {
            *out << " (";
            for (int i = 0; i < L.size(); i++) *out << (i ? ", " : "") << "c" << L[i]->id;
            *out << ")";
        }
        *out << "\n";
    }
}

// ------------------------------------------------------------ search
void Engine::cmdSearch(const std::string& termIn) {
    std::string term = termIn;
    bool prefix = false;
    if (!term.empty() && term[term.size() - 1] == '*') {
        prefix = true;
        term = term.substr(0, term.size() - 1);
    }
    bool ok = !term.empty();
    for (size_t i = 0; i < term.size(); i++)
        if (!isAlnumAscii(term[i])) ok = false;
    if (!ok) { err("search takes one word or a prefix ending in *"); return; }
    term = toLower(term);
    IdSet passed;
    int live = 0;
    PostingList hits;
    if (!prefix) {
        for (int i = 0; i < docs.size(); i++) {
            if (docs[i]->binned) continue;
            live++;
            if (docs[i]->head->bloom->has(term)) passed.put(docs[i]->fileId, 1);
        }
        if (passed.size() == 0) { *out << "no matches\n"; return; }  // the B+ tree is skipped
        const PostingList* L = index->find(term);
        if (L)
            for (int i = 0; i < L->size(); i++)
                if (passed.has((*L)[i].file)) hits.push((*L)[i]);
    } else {
        index->collectPrefix(term, hits);
    }
    int matches = 0, docCount = 0;
    unsigned long long lastFile = 0;
    for (int i = 0; i < hits.size(); i++) {
        Doc** dp = files.find(hits[i].file);
        if (!dp || (*dp)->binned) continue;  // binned documents filtered at query time
        Doc* d = *dp;
        LineNode* n = d->text.find(hits[i].line);
        if (!n) continue;  // e.g. a staged deletion
        *out << displayName(d) << ":" << d->text.tree.rank(n) << " [" << n->author << "] " << n->text << "\n";
        matches++;
        if (d->fileId != lastFile) {
            docCount++;
            lastFile = d->fileId;
        }
    }
    if (matches == 0) { *out << "no matches\n"; return; }
    *out << plural(matches, "match", "matches") << " in " << plural(docCount, "document", "documents");
    if (prefix) *out << " (bloom: skipped for prefix queries)\n";
    else *out << " (bloom: " << passed.size() << " of " << live << " documents passed)\n";
}

// ------------------------------------------------------------ link graph queries
void Engine::cmdBacklinks() {
    if (!cur) { err("no document is open"); return; }
    Vertex* v = links.get(cur->fileId);
    if (!v) return;
    for (int i = 0; i < v->in.size(); i++) *out << displayName(*files.find(v->in[i].other)) << "\n";
}

void Engine::cmdRelated(const std::string& hs) {
    long h;
    if (!parseNum(hs, h)) { err("usage: related <h>"); return; }
    if (!cur) { err("no document is open"); return; }
    // Breadth-first search along outgoing links with the ring queue.
    IdSet dist;
    RingQueue<unsigned long long> q;
    dist.put(cur->fileId, 0);
    q.push(cur->fileId);
    while (!q.empty()) {
        unsigned long long u = q.pop();
        int du = *dist.find(u);
        if (du >= h) continue;
        Vertex* v = links.get(u);
        if (!v) continue;
        for (int i = 0; i < v->out.size(); i++) {
            unsigned long long w = v->out[i].other;
            if (dist.has(w)) continue;
            dist.put(w, du + 1);
            q.push(w);
            *out << (du + 1) << " " << displayName(*files.find(w)) << "\n";
        }
    }
}

void Engine::cmdBroken() {
    for (int i = 0; i < docs.size(); i++) {
        Doc* d = docs[i];
        if (d->binned) continue;
        for (int g = 0; g < 2; g++) {
            Vertex* v = (g == 0 ? links : embeds).get(d->fileId);
            if (!v) continue;
            for (int j = 0; j < v->unres.size(); j++)
                *out << displayName(d) << " -> " << displayPath(v->unres[j].path) << (g == 0 ? " (link)" : " (embed)")
                     << "\n";
        }
    }
}

void Engine::cmdOrphans() {
    for (int i = 0; i < docs.size(); i++) {
        Doc* d = docs[i];
        if (d->binned) continue;
        Vertex* v = links.get(d->fileId);
        if (!v || v->in.size() == 0) *out << displayName(d) << "\n";
    }
}

// ------------------------------------------------------------ blocklist
void Engine::cmdBlock(const std::string& wIn, bool on) {
    bool ok = !wIn.empty();
    for (size_t i = 0; i < wIn.size(); i++)
        if (!isAlnumAscii(wIn[i])) ok = false;
    if (!ok) { err("a blocked word may contain only letters and digits"); return; }
    std::string w = toLower(wIn);
    if (on) {
        if (blockSet.has(w)) { err(w + " is already blocked"); return; }
        blockSet.put(w, 1);
        block->add(w);
        *out << "blocked " << w << "\n";
    } else {
        if (!blockSet.has(w)) { err(w + " is not blocked"); return; }
        blockSet.erase(w);
        block->remove(w);
        *out << "unblocked " << w << "\n";
    }
}

static bool strLess(const std::string& a, const std::string& b) { return a < b; }

void Engine::cmdBlocked() {
    DynArray<std::string> words;
    blockSet.each([&](const std::string& k, int&) { words.push(k); });
    stableSort(words, strLess);
    for (int i = 0; i < words.size(); i++) *out << words[i] << "\n";
    *out << "exact lookups avoided: " << avoided << "\n";
}
