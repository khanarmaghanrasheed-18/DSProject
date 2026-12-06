// engine_core.cpp - engine state, command dispatch, explorer tree, paths,
// commits, documents, operations and the derived-structure updates.
#include <fstream>
#include <iostream>
#include "engine.h"

// ------------------------------------------------------------ lifecycle
Engine::Engine()
    : exitRequested(false), stopped(false), exitCode(0), tick(0), nextFile(1), nextCommit(1), nextLine(1),
      stampCounter(0), nextBin(1), root(nullptr), cwd(nullptr), cur(nullptr), index(nullptr), block(nullptr),
      avoided(0), checking(false), checkedCount(0), out(&std::cout), curIn(nullptr), curEcho(false), runDepth(0),
      fuzzMode(false), fuzzState(0), fuzzFile(nullptr) {
    resetState();
}

Engine::~Engine() { freeAll(); }

void Engine::resetState() {
    root = new Node;
    root->name = "";
    root->folder = true;
    root->parent = nullptr;
    root->doc = nullptr;
    cwd = root;
    cur = nullptr;
    paths.put("/", root);
    index = new BPlusTree(BPTREE_ORDER);
    block = new CountingBloom(BLOCK_M, BLOCK_K);
    tick = 0;
    nextFile = nextCommit = nextLine = 1;
    nextBin = 1;
    avoided = 0;
}

static void freeNodeTree(Node* n) {
    for (int i = 0; i < n->kids.size(); i++) freeNodeTree(n->kids[i]);
    delete n;
}

void Engine::freeAll() {
    // Documents first (their heads release commits), then the trees.
    for (int i = docs.size() - 1; i >= 0; i--) {
        Doc* d = docs[i];
        Commit* h = d->head;
        d->head = nullptr;
        delete d;
        release(h);
    }
    docs.clear();
    files.clear();
    // Any commit left over would be a reference-count bug; free defensively.
    DynArray<Commit*> left;
    commits.each([&](const unsigned long long&, Commit*& c) { left.push(c); });
    for (int i = 0; i < left.size(); i++) {
        delete left[i]->bloom;
        delete left[i];
    }
    commits.clear();
    for (int i = 0; i < bin.size(); i++) freeNodeTree(bin[i].node);
    bin.clear();
    if (root) freeNodeTree(root);
    root = nullptr;
    paths.clear();
    delete index;
    index = nullptr;
    delete block;
    block = nullptr;
    blockSet.clear();
    links.clear();
    embeds.clear();
    cwd = nullptr;
    cur = nullptr;
}

void Engine::err(const std::string& msg) { *out << "error: " << msg << "\n"; }

// ------------------------------------------------------------ input loop
static std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) a++;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) b--;
    return s.substr(a, b - a);
}

void Engine::runStream(std::istream& in, bool echo, bool prompt) {
    std::istream* savedIn = curIn;
    bool savedEcho = curEcho;
    curIn = &in;
    curEcho = echo;
    std::string line;
    bool firstLine = true;
    while (!exitRequested && !stopped) {
        if (prompt) *out << promptText() << "$ " << std::flush;
        if (!std::getline(in, line)) {
            if (prompt) *out << "\n";
            break;
        }
        // A file saved by some Windows editors starts with a UTF-8 byte order
        // mark (EF BB BF); it is not part of the first command.
        if (firstLine && line.size() >= 3 && (unsigned char)line[0] == 0xEF && (unsigned char)line[1] == 0xBB &&
            (unsigned char)line[2] == 0xBF)
            line = line.substr(3);
        firstLine = false;
        std::string t = trim(line);
        if (t.empty() || t[0] == '#') continue;  // skipped silently, no tick
        if (echo) *out << promptText() << "$ " << t << "\n";
        execute(t);
    }
    curIn = savedIn;
    curEcho = savedEcho;
}

// Reads one merge answer from the current input (blank and # lines skipped).
bool Engine::readAnswer(std::string& ans) {
    if (fuzzMode) {
        ans = fuzzRange(2) == 0 ? "keep" : "take";
        if (fuzzFile) *fuzzFile << ans << "\n" << std::flush;
        *out << ans << "\n";
        return true;
    }
    if (!curIn) return false;
    std::string line;
    while (std::getline(*curIn, line)) {
        std::string t = trim(line);
        if (curEcho && (t.empty() || t[0] == '#')) continue;
        ans = t;
        if (curEcho) *out << t << "\n";
        return true;
    }
    return false;
}

std::string Engine::promptText() const {
    DynArray<std::string> segs;
    segs.push("root");
    DynArray<std::string> rev;
    for (const Node* n = cwd; n && n->parent; n = n->parent) rev.push(n->name);
    for (int i = rev.size() - 1; i >= 0; i--) segs.push(rev[i]);
    if (cur) segs.push(cur->node->name);
    std::string full;
    for (int i = 0; i < segs.size(); i++) {
        if (i) full += " > ";
        full += segs[i];
    }
    if ((int)full.size() <= BREADCRUMB_W) return full + " ";
    // root > ... > followed by as many trailing segments as fit (at least one).
    std::string tail = segs[segs.size() - 1];
    const std::string pre = "root > ... > ";
    for (int i = segs.size() - 2; i >= 1; i--) {
        std::string cand = segs[i] + " > " + tail;
        if ((int)(pre.size() + cand.size()) > BREADCRUMB_W) break;
        tail = cand;
    }
    return pre + tail + " ";
}

// ------------------------------------------------------------ dispatch
static void splitWords(const std::string& s, DynArray<std::string>& out) {
    size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) i++;
        if (i >= s.size()) break;
        size_t j = i;
        while (j < s.size() && s[j] != ' ' && s[j] != '\t') j++;
        out.push(s.substr(i, j - i));
        i = j;
    }
}

void Engine::execute(const std::string& line) {
    tick++;  // now(): one tick per command line, failed ones included
    DynArray<std::string> w;
    splitWords(line, w);
    const std::string& c = w[0];
    int na = w.size() - 1;
    bool countThis = checking;
#define USAGE(n, text)                \
    if (na != (n)) {                  \
        err("usage: " text);          \
        break;                        \
    }
    do {
        if (c == "pwd") { USAGE(0, "pwd"); cmdPwd(); }
        else if (c == "cd") { USAGE(1, "cd <path>"); cmdCd(w[1]); }
        else if (c == "ls") {
            if (na > 2) { err("usage: ls [name|modified|size|ext] [asc|desc]"); break; }
            DynArray<std::string> a;
            for (int i = 1; i < w.size(); i++) a.push(w[i]);
            cmdLs(a);
        }
        else if (c == "mkdir") { USAGE(1, "mkdir <name>"); cmdMkdir(w[1]); }
        else if (c == "new") { USAGE(1, "new <name>"); cmdNew(w[1]); }
        else if (c == "open") { USAGE(1, "open <name>"); cmdOpen(w[1]); }
        else if (c == "star") { USAGE(1, "star <name>"); cmdStar(w[1], true); }
        else if (c == "unstar") { USAGE(1, "unstar <name>"); cmdStar(w[1], false); }
        else if (c == "props") { USAGE(1, "props <name>"); cmdProps(w[1]); }
        else if (c == "rm") { USAGE(1, "rm <name>"); cmdRm(w[1]); }
        else if (c == "bin") { USAGE(0, "bin"); cmdBin(); }
        else if (c == "restore") { USAGE(1, "restore <n>"); cmdRestore(w[1]); }
        else if (c == "emptybin") { USAGE(0, "emptybin"); cmdEmptyBin(); }
        else if (c == "as") {
            size_t p = line.find("as");
            cmdAs(line.substr(p + 2));
        }
        else if (c == "show") { USAGE(0, "show"); cmdShow(); }
        else if (c == "authors") { USAGE(0, "authors"); cmdAuthors(); }
        else if (c == "save") { USAGE(0, "save"); cmdSave(); }
        else if (c == "discard") { USAGE(0, "discard"); cmdDiscard(); }
        else if (c == "log") { USAGE(0, "log"); cmdLog(); }
        else if (c == "view") { USAGE(1, "view <commit>"); cmdView(w[1]); }
        else if (c == "fork") { USAGE(2, "fork <doc> <new-name>"); cmdFork(w[1], w[2]); }
        else if (c == "common") { USAGE(2, "common <doc1> <doc2>"); cmdCommon(w[1], w[2]); }
        else if (c == "merge") {
            if (na != 3 || w[2] != "into") { err("usage: merge <incoming> into <current>"); break; }
            cmdMerge(w[1], w[3]);
        }
        else if (c == "search") { USAGE(1, "search <word> or search <prefix>*"); cmdSearch(w[1]); }
        else if (c == "backlinks") { USAGE(0, "backlinks"); cmdBacklinks(); }
        else if (c == "related") { USAGE(1, "related <h>"); cmdRelated(w[1]); }
        else if (c == "broken") { USAGE(0, "broken"); cmdBroken(); }
        else if (c == "orphans") { USAGE(0, "orphans"); cmdOrphans(); }
        else if (c == "similar") {
            if (na < 1 || na > 2) { err("usage: similar <k> [percent]"); break; }
            DynArray<std::string> a;
            for (int i = 1; i < w.size(); i++) a.push(w[i]);
            cmdSimilar(a);
        }
        else if (c == "block") { USAGE(1, "block <word>"); cmdBlock(w[1], true); }
        else if (c == "unblock") { USAGE(1, "unblock <word>"); cmdBlock(w[1], false); }
        else if (c == "blocked") { USAGE(0, "blocked"); cmdBlocked(); }
        else if (c == "fptest") {
            USAGE(4, "fptest <bloom|counting> <m> <k> <n>");
            DynArray<std::string> a;
            for (int i = 1; i < w.size(); i++) a.push(w[i]);
            cmdFptest(a);
        }
        else if (c == "check") {
            USAGE(1, "check on|off");
            countThis = false;
            cmdCheck(w[1]);
        }
        else if (c == "fuzz") { USAGE(2, "fuzz <seed> <count>"); countThis = false; cmdFuzz(w[1], w[2]); }
        else if (c == "run") { USAGE(1, "run <file>"); cmdRun(w[1]); }
        else if (c == "bporder") { USAGE(1, "bporder <m>"); cmdBporder(w[1]); }
        else if (c == "exit") { USAGE(0, "exit"); exitRequested = true; }
        else err("unknown command \"" + c + "\"");
    } while (false);
#undef USAGE
    if (checking && countThis && !stopped) {
        checkedCount++;
        std::string name, detail;
        if (!checkInvariants(name, detail)) {
            // printed to the console even during a (silent) fuzz run
            std::cout << "INVARIANT FAILED: " << name << ": " << detail << "\n";
            stopped = true;
            exitCode = 1;
        }
    }
}

void Engine::finish() {
    if (checking) {
        *out << "invariants: all ok (checked after " << checkedCount << " commands)\n";
        checking = false;
    }
    out->flush();
}

// ------------------------------------------------------------ names and paths
bool Engine::validName(const std::string& s) const {
    if (s.empty() || s.size() > 32 || s == "." || s == "..") return false;
    for (size_t i = 0; i < s.size(); i++) {
        char c = s[i];
        if (!(isAlnumAscii(c) || c == '.' || c == '_' || c == '-')) return false;
    }
    return true;
}

bool Engine::validAuthor(const std::string& s) const {
    if (s.empty() || s.size() > 16) return false;
    for (size_t i = 0; i < s.size(); i++)
        if (!isAlnumAscii(s[i])) return false;
    return true;
}

std::string Engine::pathOf(const Node* n) const {
    if (!n || !n->parent) return "/";
    std::string p = pathOf(n->parent);
    if (p == "/") return "/" + n->name;
    return p + "/" + n->name;
}

std::string Engine::folderOfPath(const std::string& absPath) const {
    size_t k = absPath.rfind('/');
    if (k == 0 || k == std::string::npos) return "/";
    return absPath.substr(0, k);
}

// A document in the current folder is printed by name, any other by path.
std::string Engine::displayPath(const std::string& absPath) const {
    if (folderOfPath(absPath) == pathOf(cwd)) return absPath.substr(absPath.rfind('/') + 1);
    return absPath;
}
std::string Engine::displayName(const Doc* d) const { return displayPath(pathOf(d->node)); }

Node* Engine::findChild(Node* folder, const std::string& name) const {
    for (int i = 0; i < folder->kids.size(); i++)
        if (folder->kids[i]->name == name) return folder->kids[i];
    return nullptr;
}

Node* Engine::resolve(const std::string& path, int& status) const {
    status = 0;
    Node* n = (!path.empty() && path[0] == '/') ? root : cwd;
    size_t i = 0;
    while (i < path.size()) {
        while (i < path.size() && path[i] == '/') i++;
        if (i >= path.size()) break;
        size_t j = path.find('/', i);
        if (j == std::string::npos) j = path.size();
        std::string seg = path.substr(i, j - i);
        i = j;
        if (seg == ".") continue;
        if (seg == "..") {
            if (!n->parent) {
                status = 2;
                return nullptr;
            }
            n = n->parent;
            continue;
        }
        if (!n->folder) {
            status = 1;
            return nullptr;
        }
        Node* c = findChild(n, seg);
        if (!c) {
            status = 1;
            return nullptr;
        }
        n = c;
    }
    return n;
}

Doc* Engine::resolveDoc(const std::string& arg, bool reportErrors) {
    int st;
    Node* n = resolve(arg, st);
    if (!n) {
        if (reportErrors) err(arg + " does not exist");
        return nullptr;
    }
    if (n->folder) {
        if (reportErrors) err(arg + " is a folder, not a document");
        return nullptr;
    }
    return n->doc;
}

void Engine::registerSubtree(Node* n) {
    paths.put(pathOf(n), n);
    if (n->doc) n->doc->binned = false;
    for (int i = 0; i < n->kids.size(); i++) registerSubtree(n->kids[i]);
}
void Engine::unregisterSubtree(Node* n) {
    paths.erase(pathOf(n));
    if (n->doc) n->doc->binned = true;
    for (int i = 0; i < n->kids.size(); i++) unregisterSubtree(n->kids[i]);
}
void Engine::collectDocs(Node* n, DynArray<Doc*>& outDocs) const {
    if (n->doc) outDocs.push(n->doc);
    for (int i = 0; i < n->kids.size(); i++) collectDocs(n->kids[i], outDocs);
}
int Engine::docCountIn(Node* n) const {
    DynArray<Doc*> d;
    collectDocs(n, d);
    return d.size();
}

// FileID of the live document at an absolute path, or 0.
unsigned long long Engine::liveDocAt(const std::string& absPath) const {
    Node** n = paths.find(absPath);
    if (!n || (*n)->folder || !(*n)->doc || (*n)->doc->binned) return 0;
    return (*n)->doc->fileId;
}

// Inserts "_restored" before the extension until the name is unique.
std::string Engine::uniqueName(Node* folder, const std::string& name) const {
    std::string nm = name;
    while (findChild(folder, nm)) {
        size_t dot = nm.rfind('.');
        if (dot == std::string::npos || dot == 0) nm += "_restored";
        else nm = nm.substr(0, dot) + "_restored" + nm.substr(dot);
    }
    return nm;
}

// ------------------------------------------------------------ commits
Commit* Engine::makeCommit(Commit* p1, Commit* p2) {
    Commit* c = new Commit;
    c->id = nextCommit++;
    c->p1 = p1;
    c->p2 = p2;
    c->tick = tick;
    int d1 = p1 ? p1->depth : -1, d2 = p2 ? p2->depth : -1;
    c->depth = 1 + (d1 > d2 ? d1 : d2);
    c->refs = 0;
    c->stampA = c->stampB = 0;
    if (p1) {
        c->bloom = new Bloom(*p1->bloom);
        retain(p1);
    } else c->bloom = new Bloom(COMMIT_BLOOM_BITS, COMMIT_BLOOM_K);
    if (p2) {
        c->bloom->orWith(*p2->bloom);
        retain(p2);
    }
    commits.put(c->id, c);
    return c;
}

// Drops one reference; a commit reaching 0 is freed and its parents' counts
// drop in turn (cascading upward, iteratively).
void Engine::release(Commit* c) {
    Stack<Commit*> st;
    if (c) st.push(c);
    while (!st.empty()) {
        Commit* x = st.pop();
        if (--x->refs > 0) continue;
        if (x->p1) st.push(x->p1);
        if (x->p2) st.push(x->p2);
        commits.erase(x->id);
        delete x->bloom;
        delete x;
    }
}

void Engine::setHead(Doc* d, Commit* c) {
    retain(c);
    Commit* old = d->head;
    d->head = c;
    if (old) release(old);
}

// Stamps every ancestor (through all parents) of head with a fresh stamp.
void Engine::stampAncestors(Commit* head, bool first, DynArray<Commit*>* list) {
    unsigned long long s = ++stampCounter;
    Stack<Commit*> st;
    st.push(head);
    while (!st.empty()) {
        Commit* c = st.pop();
        unsigned long long& mark = first ? c->stampA : c->stampB;
        if (mark == s) continue;
        mark = s;
        if (list) list->push(c);
        if (c->p1) st.push(c->p1);
        if (c->p2) st.push(c->p2);
    }
}

// LCA: among commits stamped by both heads, the deepest, ties to lowest id.
// Leaves stampA = ancestors of a, stampB = ancestors of b.
Commit* Engine::findLCA(Commit* a, Commit* b) {
    DynArray<Commit*> la, lb;
    stampAncestors(a, true, &la);
    unsigned long long sa = stampCounter;
    stampAncestors(b, false, &lb);
    unsigned long long sb = stampCounter;
    Commit* best = nullptr;
    for (int i = 0; i < lb.size(); i++) {
        Commit* c = lb[i];
        if (c->stampA != sa || c->stampB != sb) continue;
        if (!best || c->depth > best->depth || (c->depth == best->depth && c->id < best->id)) best = c;
    }
    return best;
}

// ------------------------------------------------------------ documents
Doc* Engine::createDoc(Node* folder, const std::string& name, Commit* head) {
    Node* n = new Node;
    n->name = name;
    n->folder = false;
    n->parent = folder;
    Doc* d = new Doc;
    d->fileId = nextFile++;
    d->node = n;
    d->head = nullptr;
    d->modTick = tick;
    d->starred = false;
    d->binned = false;
    n->doc = d;
    folder->kids.push(n);
    paths.put(pathOf(n), n);
    files.put(d->fileId, d);
    docs.push(d);
    setHead(d, head);
    links.addVertex(d->fileId);
    embeds.addVertex(d->fileId);
    return d;
}

// Frees a document permanently (emptybin). Its node is freed by the caller.
void Engine::destroyDoc(Doc* d) {
    links.removeVertex(d->fileId);
    embeds.removeVertex(d->fileId);
    files.erase(d->fileId);
    for (int i = 0; i < docs.size(); i++)
        if (docs[i] == d) {
            docs.removeAt(i);
            break;
        }
    if (cur == d) cur = nullptr;
    Commit* h = d->head;
    delete d;
    release(h);
}

std::string Engine::opName(const Op& op) {
    const char* n = op.type == OP_INSERT ? "InsertLine" : op.type == OP_DELETE ? "DeleteLine" : "EditLine";
    return std::string(n) + "(L" + std::to_string(op.line) + ")";
}

void Engine::applyOp(TextState& t, const Op& op) {
    if (op.type == OP_INSERT) {
        if (!t.insertAfterId(op.line, op.anchor, op.newText, op.author))
            t.insertAfterNode(op.line, t.tree.last(), op.newText, op.author);
    } else if (op.type == OP_DELETE) {
        t.erase(op.line);
    } else {
        LineNode* n = t.find(op.line);
        if (n) {
            n->text = op.newText;
            n->author = op.author;
        }
    }
}

// Insert becomes Delete, Delete becomes Insert after prevLineID, Edit swaps.
void Engine::applyInverse(TextState& t, const Op& op) {
    if (op.type == OP_INSERT) {
        t.erase(op.line);
    } else if (op.type == OP_DELETE) {
        if (!t.insertAfterId(op.line, op.anchor, op.oldText, op.oldAuthor))
            t.insertAfterNode(op.line, nullptr, op.oldText, op.oldAuthor);
    } else {
        LineNode* n = t.find(op.line);
        if (n) {
            n->text = op.oldText;
            n->author = op.oldAuthor;
        }
    }
}

// Text at a commit: walk the first parents, push them on a stack, pop them
// oldest-first and apply their ops to an empty tree.
void Engine::replayChain(Commit* head, TextState& t) {
    t.clear();
    Stack<Commit*> st;
    for (Commit* c = head; c; c = c->p1) st.push(c);
    while (!st.empty()) {
        Commit* c = st.pop();
        for (int i = 0; i < c->ops.size(); i++) applyOp(t, c->ops.get(i));
    }
}

// Saved text of a document: the working text with staged ops undone.
void Engine::savedText(Doc* d, TextState& t) {
    t.copyFrom(d->text);
    for (int i = d->staged.size() - 1; i >= 0; i--) applyInverse(t, d->staged.get(i));
}

long Engine::docSize(Doc* d) const {
    long s = 0;
    for (LineNode* x = d->text.tree.first(); x; x = LineTree::next(x)) s += (long)x->text.size() + 1;
    return s;
}

// ------------------------------------------------------------ blocklist checks
bool Engine::isBlockedToken(const std::string& tok, bool count) {
    if (!block->mayContain(tok)) {
        if (count) avoided++;  // a zero counter: exact set not consulted
        return false;
    }
    return blockSet.has(tok);
}

void Engine::warnBlocked(TextState& t, unsigned long long lineId, const std::string& text) {
    DynArray<std::string> toks, warned;
    tokenize(text, toks);
    for (int i = 0; i < toks.size(); i++) {
        if (!isBlockedToken(toks[i], true)) continue;
        bool dup = false;
        for (int j = 0; j < warned.size(); j++)
            if (warned[j] == toks[i]) dup = true;
        if (dup) continue;
        warned.push(toks[i]);
        LineNode* n = t.find(lineId);
        int ln = n ? t.tree.rank(n) : 0;
        *out << "warning: line " << ln << " contains blocked word \"" << toks[i] << "\"\n";
    }
}

int Engine::blockedLines(Doc* d) {
    if (blockSet.size() == 0) return 0;
    int c = 0;
    for (LineNode* x = d->text.tree.first(); x; x = LineTree::next(x)) {
        DynArray<std::string> toks;
        tokenize(x->text, toks);
        for (int i = 0; i < toks.size(); i++)
            if (isBlockedToken(toks[i], false)) {
                c++;
                break;
            }
    }
    return c;
}

// ------------------------------------------------------------ references
// Finds [[target]] and {{embed:target}} in a line. A target is a name (same
// folder as the document) or an absolute path; anything else is plain text.
void Engine::scanRefs(const std::string& text, const std::string& folder, DynArray<RefTok>& refsOut) const {
    size_t i = 0;
    while (i + 1 < text.size()) {
        bool isLink = text.compare(i, 2, "[[") == 0;
        bool isEmbed = text.compare(i, 8, "{{embed:") == 0;
        if (!isLink && !isEmbed) {
            i++;
            continue;
        }
        size_t start = i + (isLink ? 2 : 8);
        size_t close = text.find(isLink ? "]]" : "}}", start);
        if (close == std::string::npos) {
            i++;
            continue;
        }
        std::string target = text.substr(start, close - start);
        bool ok = false;
        std::string abs;
        if (!target.empty() && target[0] == '/') {
            // absolute path: every segment must be a valid name
            ok = target.size() > 1;
            size_t a = 1;
            while (ok && a <= target.size()) {
                size_t b = target.find('/', a);
                if (b == std::string::npos) b = target.size();
                if (!validName(target.substr(a, b - a))) ok = false;
                a = b + 1;
            }
            abs = target;
        } else {
            ok = validName(target);
            abs = folder == "/" ? "/" + target : folder + "/" + target;
        }
        if (ok) {
            RefTok r = {isEmbed, abs};
            refsOut.push(r);
            i = close + 2;
        } else i++;
    }
}

void Engine::addDeltas(DynArray<RefDelta>& acc, const DynArray<RefTok>& refs, int sign) {
    for (int i = 0; i < refs.size(); i++) {
        bool found = false;
        for (int j = 0; j < acc.size() && !found; j++)
            if (acc[j].embed == refs[i].embed && acc[j].path == refs[i].path) {
                acc[j].delta += sign;
                found = true;
            }
        if (!found) {
            RefDelta d = {refs[i].embed, refs[i].path, sign};
            acc.push(d);
        }
    }
}

void Engine::opDeltas(Doc* d, const Op& op, DynArray<RefDelta>& acc) {
    std::string folder = pathOf(d->node->parent);
    DynArray<RefTok> oldR, newR;
    if (op.type != OP_INSERT) scanRefs(op.oldText, folder, oldR);
    if (op.type != OP_DELETE) scanRefs(op.newText, folder, newR);
    addDeltas(acc, newR, +1);
    addDeltas(acc, oldR, -1);
}

void Engine::applyRefDelta(DocGraph& g, unsigned long long src, const RefDelta& rd) {
    if (rd.delta == 0) return;
    unsigned long long t = liveDocAt(rd.path);
    if (t) g.bumpEdge(src, t, rd.delta);
    else g.bumpUnresolved(src, rd.path, rd.delta);
}

// A document appeared at absPath: matching unresolved entries become edges.
void Engine::resolvePending(const std::string& absPath, unsigned long long file) {
    DocGraph* gs[2] = {&links, &embeds};
    for (int g = 0; g < 2; g++) {
        DocGraph& G = *gs[g];
        for (int i = 0; i < G.verts.size(); i++) {
            Vertex* v = G.verts[i];
            for (int j = 0; j < v->unres.size(); j++)
                if (v->unres[j].path == absPath) {
                    int cnt = v->unres[j].count;
                    unsigned long long src = v->file;
                    v->unres.removeAt(j);
                    G.bumpEdge(src, file, cnt);
                    break;
                }
        }
    }
}

// A document left the live set: drop its vertex; links pointing at it
// become unresolved entries of their sources.
void Engine::unresolveDoc(Doc* d) {
    std::string p = pathOf(d->node);
    DocGraph* gs[2] = {&links, &embeds};
    for (int g = 0; g < 2; g++) {
        DocGraph& G = *gs[g];
        Vertex* v = G.get(d->fileId);
        if (!v) continue;
        DynArray<Edge> in = v->in;
        G.removeVertex(d->fileId);
        for (int i = 0; i < in.size(); i++)
            if (in[i].other != d->fileId) G.bumpUnresolved(in[i].other, p, in[i].count);
    }
}

// Re-adds a restored document's references by rescanning its saved text.
void Engine::rescanDocRefs(Doc* d) {
    links.addVertex(d->fileId);
    embeds.addVertex(d->fileId);
    std::string folder = pathOf(d->node->parent);
    for (LineNode* x = d->text.tree.first(); x; x = LineTree::next(x)) {
        DynArray<RefTok> r;
        scanRefs(x->text, folder, r);
        DynArray<RefDelta> acc;
        addDeltas(acc, r, +1);
        for (int i = 0; i < acc.size(); i++) applyRefDelta(acc[i].embed ? embeds : links, d->fileId, acc[i]);
    }
}

std::string Engine::cycleString(const DynArray<unsigned long long>& cyc) const {
    std::string s;
    for (int i = 0; i < cyc.size(); i++) {
        Doc** d = files.find(cyc[i]);
        if (i) s += " -> ";
        s += d ? displayName(*d) : "?";
    }
    return s;
}

void Engine::indexOp(Doc* d, const Op& op) {
    Posting p = {d->fileId, op.line};
    DynArray<std::string> oldT, newT;
    if (op.type != OP_INSERT) distinctTokens(op.oldText, oldT);
    if (op.type != OP_DELETE) distinctTokens(op.newText, newT);
    // EditLine: remove from tokens only in the old text, add to tokens only in the new.
    for (int i = 0; i < oldT.size(); i++) {
        bool inNew = false;
        for (int j = 0; j < newT.size() && !inNew; j++) inNew = newT[j] == oldT[i];
        if (!inNew) index->remove(oldT[i], p);
    }
    for (int i = 0; i < newT.size(); i++) {
        bool inOld = false;
        for (int j = 0; j < oldT.size() && !inOld; j++) inOld = oldT[j] == newT[i];
        if (!inOld) index->add(newT[i], p);
    }
}

void Engine::addTokensToBloom(Bloom* b, const Op& op) {
    if (op.type == OP_DELETE) return;
    DynArray<std::string> t;
    tokenize(op.newText, t);
    for (int i = 0; i < t.size(); i++) b->add(t[i]);
}

// Updates the link graph, embed graph and index from saved ops. The embed
// graph is changed on a copy first: if a new embed edge closes a cycle the
// whole change is rejected and nothing is modified.
bool Engine::updateDerived(Doc* d, const RingQueue<Op>& ops, std::string& cycle) {
    DynArray<RefDelta> acc;
    for (int i = 0; i < ops.size(); i++) opDeltas(d, ops.get(i), acc);
    bool anyEmbed = false;
    for (int i = 0; i < acc.size(); i++)
        if (acc[i].embed && acc[i].delta != 0) anyEmbed = true;
    if (anyEmbed) {
        DocGraph trial;
        trial.copyFrom(embeds);
        // positives first so an edge never drops to 0 on the way
        for (int pass = 0; pass < 2; pass++)
            for (int i = 0; i < acc.size(); i++) {
                if (!acc[i].embed) continue;
                if ((pass == 0) != (acc[i].delta > 0)) continue;
                unsigned long long t = liveDocAt(acc[i].path);
                if (t && acc[i].delta > 0 && trial.edgeCount(d->fileId, t) == 0) {
                    // a new edge u -> v: rejected if v can already reach u
                    DynArray<unsigned long long> path;
                    if (trial.findPath(t, d->fileId, path)) {
                        path.push(t);
                        cycle = cycleString(path);
                        if (t == d->fileId) {
                            DynArray<unsigned long long> self;
                            self.push(t);
                            self.push(t);
                            cycle = cycleString(self);
                        }
                        return false;
                    }
                }
                applyRefDelta(trial, d->fileId, acc[i]);
            }
        embeds.swapWith(trial);
    }
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < acc.size(); i++)
            if (!acc[i].embed && ((pass == 0) == (acc[i].delta > 0))) applyRefDelta(links, d->fileId, acc[i]);
    for (int i = 0; i < ops.size(); i++) indexOp(d, ops.get(i));
    return true;
}

// ------------------------------------------------------------ staging
void Engine::stageOp(const Op& op) {
    cur->staged.push(op);
    *out << "staged " << opName(op) << "\n";
}

// Parses "text" with \" escapes. Returns 0 ok, 1 not quoted, 2 too long, 3 extra.
static int parseQuoted(const std::string& s, std::string& textOut) {
    std::string t = trim(s);
    if (t.empty() || t[0] != '"') return 1;
    std::string r;
    size_t i = 1;
    bool closed = false;
    while (i < t.size()) {
        if (t[i] == '\\' && i + 1 < t.size() && t[i + 1] == '"') {
            r += '"';
            i += 2;
            continue;
        }
        if (t[i] == '"') {
            closed = true;
            i++;
            break;
        }
        r += t[i++];
    }
    if (!closed) return 1;
    if (i < t.size()) return 3;
    if (r.size() > (size_t)MAX_TEXT) return 2;
    textOut = r;
    return 0;
}

static bool parseInt(const std::string& s, long& v) {
    if (s.empty() || s.size() > 9) return false;
    v = 0;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] < '0' || s[i] > '9') return false;
        v = v * 10 + (s[i] - '0');
    }
    return true;
}

void Engine::cmdAs(const std::string& restIn) {
    std::string rest = trim(restIn);
    DynArray<std::string> w;
    splitWords(rest, w);
    const char* usage = "usage: as <author> add|insert|edit|delete|embed ...";
    if (w.size() < 2) {
        err(usage);
        return;
    }
    const std::string& author = w[0];
    const std::string& verb = w[1];
    // the remainder after the verb (and the line number, if any)
    size_t pos = rest.find(verb, author.size()) + verb.size();
    std::string after = rest.substr(pos);
    std::string text;
    long n = 0;
    if (verb == "add") {
        if (w.size() < 3) { err("usage: as <author> add \"text\""); return; }
    } else if (verb == "insert" || verb == "edit") {
        if (w.size() < 4) { err("usage: as <author> " + verb + " <n> \"text\""); return; }
        if (!parseInt(w[2], n)) { err("usage: as <author> " + verb + " <n> \"text\""); return; }
        size_t p2 = after.find(w[2]) + w[2].size();
        after = after.substr(p2);
    } else if (verb == "delete") {
        if (w.size() != 3 || !parseInt(w[2], n)) { err("usage: as <author> delete <n>"); return; }
    } else if (verb == "embed") {
        if (w.size() != 3) { err("usage: as <author> embed <name>"); return; }
    } else {
        err(usage);
        return;
    }
    if (!validAuthor(author)) {
        err("invalid author \"" + author + "\"");
        return;
    }
    if (!cur) {
        err("no document is open");
        return;
    }
    if (verb == "add" || verb == "insert" || verb == "edit") {
        int r = parseQuoted(after, text);
        if (r == 1) { err("text must be inside double quotes"); return; }
        if (r == 2) { err("line text is longer than 200 characters"); return; }
        if (r == 3) { err("usage: as <author> " + verb + (verb == "add" ? "" : " <n>") + " \"text\""); return; }
    }
    int lines = cur->text.lines();
    TextState& T = cur->text;
    if (verb == "embed") {
        Doc* target = resolveDoc(w[2], true);
        if (!target) return;
        if (target == cur) {
            DynArray<unsigned long long> c;
            c.push(cur->fileId);
            c.push(cur->fileId);
            err("embed rejected, it would create a cycle");
            *out << "  " << cycleString(c) << "\n";
            return;
        }
        DynArray<unsigned long long> path;
        if (embeds.findPath(target->fileId, cur->fileId, path)) {
            path.push(target->fileId);
            err("embed rejected, it would create a cycle");
            *out << "  " << cycleString(path) << "\n";
            return;
        }
        if (target->node->parent == cur->node->parent) text = "{{embed:" + target->node->name + "}}";
        else text = "{{embed:" + pathOf(target->node) + "}}";
    }
    if (verb == "add" || verb == "embed" || verb == "insert") {
        if (lines >= MAX_LINES) {
            err("limit of 5000 lines per document reached");
            return;
        }
        LineNode* anchor = nullptr;
        if (verb == "insert") {
            if (n < 1 || n > lines + 1) {
                err("cannot insert at line " + std::to_string(n) + " (the document has " + std::to_string(lines) +
                    " lines; use 1 to " + std::to_string(lines + 1) + ")");
                return;
            }
            anchor = n == 1 ? nullptr : T.tree.select((int)n - 1);
        } else anchor = T.tree.last();
        Op op;
        op.type = OP_INSERT;
        op.line = nextLine++;
        op.anchor = anchor ? anchor->id : 0;
        op.newText = text;
        op.author = author;
        T.insertAfterNode(op.line, anchor, text, author);
        stageOp(op);
        warnBlocked(T, op.line, text);
        return;
    }
    if (n < 1 || n > lines) {
        err("line " + std::to_string(n) + " does not exist (the document has " + std::to_string(lines) + " lines)");
        return;
    }
    LineNode* node = T.tree.select((int)n);
    Op op;
    op.line = node->id;
    op.oldText = node->text;
    op.oldAuthor = node->author;
    op.author = author;
    op.anchor = 0;
    if (verb == "edit") {
        op.type = OP_EDIT;
        op.newText = text;
        node->text = text;
        node->author = author;
        stageOp(op);
        warnBlocked(T, op.line, text);
    } else {
        op.type = OP_DELETE;
        LineNode* pv = LineTree::prev(node);
        op.anchor = pv ? pv->id : 0;
        T.erase(node->id);
        stageOp(op);
    }
}
