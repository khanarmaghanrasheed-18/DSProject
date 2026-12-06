// avl.h - order-statistic AVL tree holding the lines of one document.
// The in-order sequence of nodes is the line order. Every node keeps its
// subtree size so select(k) and rank(node) run in O(log N). There are no keys:
// a new line is inserted directly after an anchor node.
#pragma once
#include "ds.h"

struct LineNode {
    unsigned long long id;              // LineID
    std::string text;    // line text
    std::string author;  // author who last wrote the line
    LineNode* l;
    LineNode* r;
    LineNode* p;
    int h;   // height (a leaf has height 1)
    int sz;  // number of nodes in this subtree
};

class LineTree {
public:
    LineNode* root;

    LineTree() : root(nullptr) {}
    LineTree(const LineTree&) = delete;
    LineTree& operator=(const LineTree&) = delete;
    ~LineTree() { clear(); }

    static int H(const LineNode* x) { return x ? x->h : 0; }
    static int S(const LineNode* x) { return x ? x->sz : 0; }
    int size() const { return S(root); }

    void clear() {
        freeSubtree(root);
        root = nullptr;
    }

    // Inserts n directly after anchor (anchor == nullptr means at the top).
    // If the anchor has no right child, n becomes its right child; otherwise n
    // becomes the left child of the leftmost node of the anchor's right subtree.
    void insertAfter(LineNode* anchor, LineNode* n) {
        n->l = n->r = n->p = nullptr;
        n->h = 1;
        n->sz = 1;
        if (!root) {
            root = n;
            return;
        }
        LineNode* x;
        if (!anchor) {
            x = root;
            while (x->l) x = x->l;
            x->l = n;
        } else if (!anchor->r) {
            x = anchor;
            x->r = n;
        } else {
            x = anchor->r;
            while (x->l) x = x->l;
            x->l = n;
        }
        n->p = x;
        rebalanceUp(x);
    }

    // Unlinks n from the tree (the caller deletes it). A node with two
    // children is replaced by its in-order successor node (nodes are moved,
    // never their data, so LineID-map pointers stay valid).
    void erase(LineNode* n) {
        LineNode* start;
        if (!n->l || !n->r) {
            LineNode* child = n->l ? n->l : n->r;
            replaceInParent(n, child);
            if (child) child->p = n->p;
            start = n->p;
        } else {
            LineNode* s = n->r;
            while (s->l) s = s->l;
            if (s->p == n) {
                start = s;
            } else {
                start = s->p;
                s->p->l = s->r;
                if (s->r) s->r->p = s->p;
                s->r = n->r;
                s->r->p = s;
            }
            s->l = n->l;
            s->l->p = s;
            replaceInParent(n, s);
            s->p = n->p;
            s->h = n->h;
            s->sz = n->sz;
        }
        n->l = n->r = n->p = nullptr;
        rebalanceUp(start);
    }

    // Node at line k (1-based), or nullptr.
    LineNode* select(int k) const {
        LineNode* x = root;
        while (x) {
            int ls = S(x->l);
            if (k <= ls) x = x->l;
            else if (k == ls + 1) return x;
            else {
                k -= ls + 1;
                x = x->r;
            }
        }
        return nullptr;
    }

    // Line number of a node (1-based).
    int rank(const LineNode* n) const {
        int r = S(n->l) + 1;
        while (n->p) {
            if (n == n->p->r) r += S(n->p->l) + 1;
            n = n->p;
        }
        return r;
    }

    LineNode* first() const {
        LineNode* x = root;
        if (!x) return nullptr;
        while (x->l) x = x->l;
        return x;
    }
    LineNode* last() const {
        LineNode* x = root;
        if (!x) return nullptr;
        while (x->r) x = x->r;
        return x;
    }
    static LineNode* next(LineNode* x) {
        if (x->r) {
            x = x->r;
            while (x->l) x = x->l;
            return x;
        }
        while (x->p && x == x->p->r) x = x->p;
        return x->p;
    }
    static LineNode* prev(LineNode* x) {
        if (x->l) {
            x = x->l;
            while (x->r) x = x->r;
            return x;
        }
        while (x->p && x == x->p->l) x = x->p;
        return x->p;
    }

    // Deep copy with the same shape (used by fork and by merge's working copy).
    void copyFrom(const LineTree& o) {
        clear();
        root = cloneNode(o.root, nullptr);
    }
    void swapWith(LineTree& o) {
        LineNode* t = root;
        root = o.root;
        o.root = t;
    }

    // Invariant check: balance, heights, sizes and parent pointers.
    // Returns false and fills name/detail on the first problem.
    bool verify(std::string& name, std::string& detail) const {
        if (root && root->p) {
            name = "avl-parent";
            detail = "root has a parent";
            return false;
        }
        return verifyNode(root, name, detail);
    }

private:
    static void freeSubtree(LineNode* x) {
        // Iterative post-order free with an explicit stack.
        if (!x) return;
        Stack<LineNode*> st;
        st.push(x);
        while (!st.empty()) {
            LineNode* n = st.pop();
            if (n->l) st.push(n->l);
            if (n->r) st.push(n->r);
            delete n;
        }
    }
    static LineNode* cloneNode(const LineNode* x, LineNode* parent) {
        if (!x) return nullptr;
        LineNode* n = new LineNode{x->id, x->text, x->author, nullptr, nullptr, parent, x->h, x->sz};
        n->l = cloneNode(x->l, n);
        n->r = cloneNode(x->r, n);
        return n;
    }
    static void update(LineNode* x) {
        int hl = H(x->l), hr = H(x->r);
        x->h = 1 + (hl > hr ? hl : hr);
        x->sz = 1 + S(x->l) + S(x->r);
    }
    void replaceInParent(LineNode* oldN, LineNode* newN) {
        if (!oldN->p) root = newN;
        else if (oldN->p->l == oldN) oldN->p->l = newN;
        else oldN->p->r = newN;
    }
    // Rotations update heights, sizes and parent pointers.
    LineNode* rotateLeft(LineNode* x) {
        LineNode* y = x->r;
        x->r = y->l;
        if (y->l) y->l->p = x;
        replaceInParent(x, y);
        y->p = x->p;
        y->l = x;
        x->p = y;
        update(x);
        update(y);
        return y;
    }
    LineNode* rotateRight(LineNode* x) {
        LineNode* y = x->l;
        x->l = y->r;
        if (y->r) y->r->p = x;
        replaceInParent(x, y);
        y->p = x->p;
        y->r = x;
        x->p = y;
        update(x);
        update(y);
        return y;
    }
    // Walks from x to the root, fixing heights and sizes and rotating where
    // the balance factor leaves [-1, 1]. Sizes change on every ancestor.
    void rebalanceUp(LineNode* x) {
        while (x) {
            update(x);
            int bf = H(x->l) - H(x->r);
            if (bf > 1) {
                if (H(x->l->l) < H(x->l->r)) rotateLeft(x->l);  // left-right case
                x = rotateRight(x);
            } else if (bf < -1) {
                if (H(x->r->r) < H(x->r->l)) rotateRight(x->r);  // right-left case
                x = rotateLeft(x);
            }
            x = x->p;
        }
    }
    static bool verifyNode(const LineNode* x, std::string& name, std::string& detail) {
        if (!x) return true;
        if (x->l && x->l->p != x) {
            name = "avl-parent";
            detail = "node L" + std::to_string(x->l->id) + " has a wrong parent pointer";
            return false;
        }
        if (x->r && x->r->p != x) {
            name = "avl-parent";
            detail = "node L" + std::to_string(x->r->id) + " has a wrong parent pointer";
            return false;
        }
        if (!verifyNode(x->l, name, detail) || !verifyNode(x->r, name, detail)) return false;
        int hl = H(x->l), hr = H(x->r);
        int bf = hl - hr;
        if (bf > 1 || bf < -1) {
            name = "avl-balance";
            detail = "node L" + std::to_string(x->id) + ", balance factor " + std::to_string(bf);
            return false;
        }
        if (x->h != 1 + (hl > hr ? hl : hr)) {
            name = "avl-height";
            detail = "node L" + std::to_string(x->id) + " stores height " + std::to_string(x->h);
            return false;
        }
        if (x->sz != 1 + S(x->l) + S(x->r)) {
            name = "avl-size";
            detail = "node L" + std::to_string(x->id) + " stores size " + std::to_string(x->sz);
            return false;
        }
        return true;
    }
};

// The text of a document: the AVL tree plus the LineID -> node hash map.
struct TextState {
    LineTree tree;
    HashMap<unsigned long long, LineNode*, IdHash> map;

    int lines() const { return tree.size(); }
    LineNode* find(unsigned long long id) const {
        LineNode** p = map.find(id);
        return p ? *p : nullptr;
    }
    // Inserts a line after the line anchorId (0 = top). Returns nullptr if the
    // anchor does not exist.
    LineNode* insertAfterId(unsigned long long id, unsigned long long anchorId, const std::string& text, const std::string& author) {
        LineNode* anchor = nullptr;
        if (anchorId != 0) {
            anchor = find(anchorId);
            if (!anchor) return nullptr;
        }
        return insertAfterNode(id, anchor, text, author);
    }
    LineNode* insertAfterNode(unsigned long long id, LineNode* anchor, const std::string& text, const std::string& author) {
        LineNode* n = new LineNode{id, text, author, nullptr, nullptr, nullptr, 1, 1};
        tree.insertAfter(anchor, n);
        map.put(id, n);
        return n;
    }
    bool erase(unsigned long long id) {
        LineNode* n = find(id);
        if (!n) return false;
        tree.erase(n);
        map.erase(id);
        delete n;
        return true;
    }
    void clear() {
        tree.clear();
        map.clear();
    }
    // Deep copy (same LineIDs); the map is rebuilt for the new nodes.
    void copyFrom(const TextState& o) {
        clear();
        tree.copyFrom(o.tree);
        for (LineNode* x = tree.first(); x; x = LineTree::next(x)) map.put(x->id, x);
    }
    void swapWith(TextState& o) {
        tree.swapWith(o.tree);
        map.swapWith(o.map);
    }
};
