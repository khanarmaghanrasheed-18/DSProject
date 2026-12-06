// bptree.h - B+ tree inverted index: token -> sorted posting list.
// An internal node has at most m children (m - 1 keys) and at least ceil(m/2)
// children (the root may have 2). A leaf holds at most m - 1 keys and at least
// ceil((m - 1) / 2). Leaves are linked left to right for prefix range scans.
#pragma once
#include "ds.h"

// Default order, a compile-time constant (fuzz runs use order 3).
const int BPTREE_ORDER = 4;

struct Posting {
    unsigned long long file;
    unsigned long long line;
};
inline bool postingLess(const Posting& a, const Posting& b) {
    return a.file < b.file || (a.file == b.file && a.line < b.line);
}
inline bool postingEq(const Posting& a, const Posting& b) { return a.file == b.file && a.line == b.line; }

typedef DynArray<Posting> PostingList;

struct BNode {
    bool leaf;
    int n;               // number of keys
    std::string* keys;   // capacity order + 1
    BNode** kids;        // internal: capacity order + 2
    PostingList** lists; // leaf: one posting list per key
    BNode* next;         // leaf link
};

class BPlusTree {
public:
    explicit BPlusTree(int order = BPTREE_ORDER);
    BPlusTree(const BPlusTree&) = delete;
    BPlusTree& operator=(const BPlusTree&) = delete;
    ~BPlusTree();

    int order() const { return m; }
    // Adds a posting to a token (no duplicates).
    void add(const std::string& key, const Posting& p);
    // Removes a posting; the key is removed when its list becomes empty.
    void remove(const std::string& key, const Posting& p);
    const PostingList* find(const std::string& key) const;
    // Leaf range scan: postings of every key starting with prefix, merged,
    // sorted by FileID then LineID, duplicates removed.
    void collectPrefix(const std::string& prefix, PostingList& out) const;
    // Removes every posting whose file is in the set (emptybin).
    void purgeFiles(const IdSet& files);
    // Copies the postings of file src to file dst (fork). dst must be larger
    // than every FileID already present so lists stay sorted.
    void copyFile(unsigned long long src, unsigned long long dst);
    long totalPostings() const;
    int keyCount() const;
    BNode* firstLeaf() const;
    // Structural invariant check: key order, node fill, separators, leaf links.
    bool verify(std::string& name, std::string& detail) const;
    // Moves all content into a new tree of a different order.
    void rebuildWithOrder(int newOrder);
    // Level-by-level key dump, e.g. "[honey] | [flour] [milk] | [eggs] [flour] ..."
    // (used by the unit tests to compare with the worked examples).
    std::string describe() const;

private:
    int m;
    BNode* root;

    BNode* newNode(bool leaf);
    void freeNode(BNode* x);
    int maxLeafKeys() const { return m - 1; }
    int minLeafKeys() const { return m / 2; }        // ceil((m-1)/2)
    int minKids() const { return (m + 1) / 2; }     // ceil(m/2)
    static int upperBound(const BNode* x, const std::string& key);
    static int lowerBound(const BNode* x, const std::string& key);
    bool insertRec(BNode* x, const std::string& key, const Posting& p, std::string& upKey, BNode*& upNode);
    void removeRec(BNode* x, const std::string& key, const Posting* p, bool& removedKey);
    void fixChild(BNode* parent, int idx);
    void fixSeparators(const std::string& key);
    void eraseKey(const std::string& key);
    static const std::string& minKey(const BNode* x);
    bool verifyRec(const BNode* x, bool isRoot, int depth, int& leafDepth, const std::string* lo,
                   const std::string* hi, std::string& name, std::string& detail) const;
};
