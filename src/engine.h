// engine.h - the PaperTrail engine: explorer tree, documents, commit DAG,
// merge, search index, graphs, similarity, blocklist and testing tools.
#pragma once
#include <iosfwd>
#include <string>
#include "avl.h"
#include "bloom.h"
#include "bptree.h"
#include "ds.h"
#include "graph.h"

const int MAX_DOCS = 50;
const int MAX_LINES = 5000;
const int MAX_TEXT = 200;
const int BREADCRUMB_W = 40;
const unsigned long long COMMIT_BLOOM_BITS = 4096 * 8;  // 4 KB
const int COMMIT_BLOOM_K = 3;
const unsigned long long BLOCK_M = 1024;
const int BLOCK_K = 3;
const int SHINGLE_W = 3;

enum OpType { OP_INSERT, OP_DELETE, OP_EDIT };

// One operation. Lines are referred to by LineID, never by line number.
//   InsertLine(line, anchor, newText, author)
//   DeleteLine(line, anchor = prevLineID, oldText, oldAuthor)  author = who deleted
//   EditLine(line, oldText, newText, oldAuthor, author)
struct Op {
    OpType type;
    unsigned long long line;
    unsigned long long anchor;
    std::string oldText;
    std::string newText;
    std::string oldAuthor;
    std::string author;
};

struct Commit {
    unsigned long long id;
    Commit* p1;
    Commit* p2;  // non-null only for merge commits
    unsigned long long tick;
    int depth;
    RingQueue<Op> ops;
    Bloom* bloom;
    int refs;  // child commits + document heads pointing here
    unsigned long long stampA;
    unsigned long long stampB;
};

struct Doc;

// A node of the N-ary explorer tree (folder or file).
struct Node {
    std::string name;
    bool folder;
    Node* parent;
    DynArray<Node*> kids;  // creation order
    Doc* doc;              // files only
};

struct Doc {
    unsigned long long fileId;
    Node* node;
    TextState text;           // working text
    RingQueue<Op> staged;     // staged ops
    Commit* head;
    unsigned long long modTick;
    bool starred;
    bool binned;
};

struct BinItem {
    int number;
    Node* node;
    std::string origFolder;  // absolute path of the original parent
    std::string origName;
};

// A link or embed found in a line: kind and absolute target path.
struct RefTok {
    bool embed;
    std::string path;
};
struct RefDelta {
    bool embed;
    std::string path;
    int delta;
};

class Engine {
public:
    Engine();
    ~Engine();
    // Runs commands from a stream. echo: print prompt + command (scripts).
    // prompt: print the prompt before reading (interactive).
    void runStream(std::istream& in, bool echo, bool prompt);
    // Prints the invariants summary when the checker is on (used at exit).
    void finish();
    bool exitRequested;
    bool stopped;  // an invariant failed
    int exitCode;

private:
    // --- state
    unsigned long long tick;
    unsigned long long nextFile, nextCommit, nextLine, stampCounter;
    int nextBin;
    Node* root;
    Node* cwd;
    Doc* cur;
    HashMap<std::string, Node*, StrHash> paths;  // absolute path -> node (path table)
    HashMap<unsigned long long, Doc*, IdHash> files;            // FileID -> document
    DynArray<Doc*> docs;                         // all documents (incl. binned), FileID order
    HashMap<unsigned long long, Commit*, IdHash> commits;       // CommitID -> commit
    DynArray<BinItem> bin;
    BPlusTree* index;
    DocGraph links;
    DocGraph embeds;
    CountingBloom* block;
    StrSet blockSet;
    long avoided;
    bool checking;
    long checkedCount;
    std::ostream* out;
    // input source for merge answers
    std::istream* curIn;
    bool curEcho;
    int runDepth;
    // fuzz support
    bool fuzzMode;
    unsigned long long fuzzState;
    std::ostream* fuzzFile;

    // --- core helpers
    void resetState();
    void freeAll();
    void execute(const std::string& line);
    std::string promptText() const;
    std::string pathOf(const Node* n) const;
    std::string displayName(const Doc* d) const;
    std::string displayPath(const std::string& absPath) const;
    std::string folderOfPath(const std::string& absPath) const;
    void err(const std::string& msg);
    bool validName(const std::string& s) const;
    bool validAuthor(const std::string& s) const;
    // Path resolution. Returns nullptr and sets status: 1 missing, 2 dotdot at root.
    Node* resolve(const std::string& path, int& status) const;
    Node* findChild(Node* folder, const std::string& name) const;
    Doc* resolveDoc(const std::string& arg, bool reportErrors);
    void registerSubtree(Node* n);
    void unregisterSubtree(Node* n);
    void collectDocs(Node* n, DynArray<Doc*>& out) const;
    int docCountIn(Node* n) const;
    unsigned long long liveDocAt(const std::string& absPath) const;
    std::string uniqueName(Node* folder, const std::string& name) const;

    // --- commits
    Commit* makeCommit(Commit* p1, Commit* p2);
    void retain(Commit* c) { c->refs++; }
    void release(Commit* c);
    void setHead(Doc* d, Commit* c);
    void stampAncestors(Commit* head, bool first, DynArray<Commit*>* list);
    Commit* findLCA(Commit* a, Commit* b);
    bool isAncestorStampA(Commit* c) const;

    // --- documents and ops
    Doc* createDoc(Node* folder, const std::string& name, Commit* head);
    void destroyDoc(Doc* d);
    static std::string opName(const Op& op);
    void applyOp(TextState& t, const Op& op);
    void applyInverse(TextState& t, const Op& op);
    void replayChain(Commit* head, TextState& t);
    void savedText(Doc* d, TextState& t);
    void stageOp(const Op& op);
    void warnBlocked(TextState& t, unsigned long long lineId, const std::string& text);
    bool isBlockedToken(const std::string& tok, bool count);
    int blockedLines(Doc* d);
    long docSize(Doc* d) const;

    // --- derived structures
    void scanRefs(const std::string& text, const std::string& folder, DynArray<RefTok>& out) const;
    static void addDeltas(DynArray<RefDelta>& acc, const DynArray<RefTok>& refs, int sign);
    void opDeltas(Doc* d, const Op& op, DynArray<RefDelta>& acc);
    void applyRefDelta(DocGraph& g, unsigned long long src, const RefDelta& rd);
    void resolvePending(const std::string& absPath, unsigned long long file);
    void unresolveDoc(Doc* d);
    bool updateDerived(Doc* d, const RingQueue<Op>& ops, std::string& cycle);
    void indexOp(Doc* d, const Op& op);
    void addTokensToBloom(Bloom* b, const Op& op);
    std::string cycleString(const DynArray<unsigned long long>& cyc) const;
    void rescanDocRefs(Doc* d);

    // --- merge input
    bool readAnswer(std::string& ans);

    // --- commands
    void cmdPwd();
    void cmdCd(const std::string& p);
    void cmdLs(const DynArray<std::string>& a);
    void cmdMkdir(const std::string& n);
    void cmdNew(const std::string& n);
    void cmdOpen(const std::string& n);
    void cmdStar(const std::string& n, bool on);
    void cmdProps(const std::string& n);
    void cmdRm(const std::string& n);
    void cmdBin();
    void cmdRestore(const std::string& n);
    void cmdEmptyBin();
    void cmdAs(const std::string& rest);
    void cmdShow();
    void showLines(Doc* d, int depth, DynArray<unsigned long long>& expanding);
    void cmdAuthors();
    void cmdSave();
    void cmdDiscard();
    void cmdLog();
    void cmdView(const std::string& c);
    void cmdFork(const std::string& src, const std::string& name);
    void cmdCommon(const std::string& a, const std::string& b);
    void cmdMerge(const std::string& inc, const std::string& tgt);
    void cmdSearch(const std::string& term);
    void cmdBacklinks();
    void cmdRelated(const std::string& h);
    void cmdBroken();
    void cmdOrphans();
    void cmdSimilar(const DynArray<std::string>& a);
    void cmdBlock(const std::string& w, bool on);
    void cmdBlocked();
    void cmdFptest(const DynArray<std::string>& a);
    void cmdCheck(const std::string& a);
    void cmdFuzz(const std::string& seed, const std::string& count);
    void cmdRun(const std::string& file);
    void cmdBporder(const std::string& m);

    // --- testing tools
    bool checkInvariants(std::string& name, std::string& detail);
    unsigned long long fuzzNext();
    int fuzzRange(int n) { return (int)(fuzzNext() % (unsigned long long)n); }
    std::string fuzzCommand();
    std::string fuzzText();
};
