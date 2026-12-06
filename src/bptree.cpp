// bptree.cpp - B+ tree implementation (insert with leaf/internal splits,
// delete with borrow and merge, leaf range scan).
#include "bptree.h"

BPlusTree::BPlusTree(int order) : m(order < 3 ? 3 : order), root(nullptr) { root = newNode(true); }

BPlusTree::~BPlusTree() { freeNode(root); }

BNode* BPlusTree::newNode(bool leaf) {
    BNode* x = new BNode;
    x->leaf = leaf;
    x->n = 0;
    x->keys = new std::string[m + 1];
    x->kids = leaf ? nullptr : new BNode*[m + 2]();
    x->lists = leaf ? new PostingList*[m + 1]() : nullptr;
    x->next = nullptr;
    return x;
}

void BPlusTree::freeNode(BNode* x) {
    if (!x) return;
    if (x->leaf) {
        for (int i = 0; i < x->n; i++) delete x->lists[i];
    } else {
        for (int i = 0; i <= x->n; i++) freeNode(x->kids[i]);
    }
    delete[] x->keys;
    delete[] x->kids;
    delete[] x->lists;
    delete x;
}

// Number of keys <= key: the child to descend into.
int BPlusTree::upperBound(const BNode* x, const std::string& key) {
    int i = 0;
    while (i < x->n && x->keys[i] <= key) i++;
    return i;
}
// Index of the first key >= key.
int BPlusTree::lowerBound(const BNode* x, const std::string& key) {
    int i = 0;
    while (i < x->n && x->keys[i] < key) i++;
    return i;
}

static void addPostingSorted(PostingList& L, const Posting& p) {
    int i = L.size();
    while (i > 0 && postingLess(p, L[i - 1])) i--;
    if (i > 0 && postingEq(L[i - 1], p)) return;  // already present
    L.insertAt(i, p);
}

// Returns true if x split; then upKey/upNode describe the new right sibling.
bool BPlusTree::insertRec(BNode* x, const std::string& key, const Posting& p, std::string& upKey, BNode*& upNode) {
    if (x->leaf) {
        int pos = lowerBound(x, key);
        if (pos < x->n && x->keys[pos] == key) {
            addPostingSorted(*x->lists[pos], p);
            return false;
        }
        for (int j = x->n; j > pos; j--) {
            x->keys[j] = x->keys[j - 1];
            x->lists[j] = x->lists[j - 1];
        }
        x->keys[pos] = key;
        x->lists[pos] = new PostingList;
        x->lists[pos]->push(p);
        x->n++;
        if (x->n <= maxLeafKeys()) return false;
        // Leaf split: the left keeps floor(n/2) keys, the first key of the new
        // right leaf is copied up to the parent.
        int leftN = x->n / 2;
        BNode* r = newNode(true);
        for (int j = leftN; j < x->n; j++) {
            r->keys[j - leftN] = x->keys[j];
            r->lists[j - leftN] = x->lists[j];
            x->lists[j] = nullptr;
        }
        r->n = x->n - leftN;
        x->n = leftN;
        r->next = x->next;
        x->next = r;
        upKey = r->keys[0];
        upNode = r;
        return true;
    }
    int idx = upperBound(x, key);
    std::string ck;
    BNode* cn = nullptr;
    if (!insertRec(x->kids[idx], key, p, ck, cn)) return false;
    for (int j = x->n; j > idx; j--) x->keys[j] = x->keys[j - 1];
    for (int j = x->n + 1; j > idx + 1; j--) x->kids[j] = x->kids[j - 1];
    x->keys[idx] = ck;
    x->kids[idx + 1] = cn;
    x->n++;
    if (x->n <= m - 1) return false;
    // Internal split: the middle key moves up.
    int mid = x->n / 2;
    BNode* r = newNode(false);
    int rn = 0;
    for (int j = mid + 1; j < x->n; j++) r->keys[rn++] = x->keys[j];
    for (int j = mid + 1; j <= x->n; j++) {
        r->kids[j - mid - 1] = x->kids[j];
        x->kids[j] = nullptr;
    }
    r->n = rn;
    upKey = x->keys[mid];
    x->n = mid;
    upNode = r;
    return true;
}

void BPlusTree::add(const std::string& key, const Posting& p) {
    std::string up;
    BNode* un = nullptr;
    if (insertRec(root, key, p, up, un)) {
        BNode* nr = newNode(false);
        nr->keys[0] = up;
        nr->kids[0] = root;
        nr->kids[1] = un;
        nr->n = 1;
        root = nr;
    }
}

const std::string& BPlusTree::minKey(const BNode* x) {
    while (!x->leaf) x = x->kids[0];
    return x->keys[0];
}

// Repairs an underfull child kids[idx] of parent by borrowing from a sibling
// that has more than the minimum, or by merging with a sibling and removing
// the separator from the parent.
void BPlusTree::fixChild(BNode* parent, int idx) {
    BNode* c = parent->kids[idx];
    BNode* left = idx > 0 ? parent->kids[idx - 1] : nullptr;
    BNode* right = idx < parent->n ? parent->kids[idx + 1] : nullptr;
    if (c->leaf) {
        if (c->n >= minLeafKeys()) return;
        if (left && left->n > minLeafKeys()) {
            for (int j = c->n; j > 0; j--) {
                c->keys[j] = c->keys[j - 1];
                c->lists[j] = c->lists[j - 1];
            }
            c->keys[0] = left->keys[left->n - 1];
            c->lists[0] = left->lists[left->n - 1];
            left->lists[left->n - 1] = nullptr;
            left->n--;
            c->n++;
            parent->keys[idx - 1] = c->keys[0];
        } else if (right && right->n > minLeafKeys()) {
            c->keys[c->n] = right->keys[0];
            c->lists[c->n] = right->lists[0];
            c->n++;
            for (int j = 0; j + 1 < right->n; j++) {
                right->keys[j] = right->keys[j + 1];
                right->lists[j] = right->lists[j + 1];
            }
            right->lists[right->n - 1] = nullptr;
            right->n--;
            parent->keys[idx] = right->keys[0];
            if (idx > 0 && c->n > 0) parent->keys[idx - 1] = c->keys[0];
        } else {
            // Merge two neighbouring leaves into the left one.
            BNode* a = left ? left : c;
            BNode* b = left ? c : right;
            int sep = left ? idx - 1 : idx;
            for (int j = 0; j < b->n; j++) {
                a->keys[a->n + j] = b->keys[j];
                a->lists[a->n + j] = b->lists[j];
                b->lists[j] = nullptr;
            }
            a->n += b->n;
            b->n = 0;
            a->next = b->next;
            for (int j = sep; j + 1 < parent->n; j++) parent->keys[j] = parent->keys[j + 1];
            for (int j = sep + 1; j < parent->n; j++) parent->kids[j] = parent->kids[j + 1];
            parent->kids[parent->n] = nullptr;
            parent->n--;
            freeNode(b);
        }
        return;
    }
    if (c->n + 1 >= minKids()) return;
    if (left && left->n + 1 > minKids()) {
        // Rotate through the parent from the left sibling.
        for (int j = c->n; j > 0; j--) c->keys[j] = c->keys[j - 1];
        for (int j = c->n + 1; j > 0; j--) c->kids[j] = c->kids[j - 1];
        c->keys[0] = parent->keys[idx - 1];
        c->kids[0] = left->kids[left->n];
        left->kids[left->n] = nullptr;
        parent->keys[idx - 1] = left->keys[left->n - 1];
        left->n--;
        c->n++;
    } else if (right && right->n + 1 > minKids()) {
        c->keys[c->n] = parent->keys[idx];
        c->kids[c->n + 1] = right->kids[0];
        c->n++;
        parent->keys[idx] = right->keys[0];
        for (int j = 0; j + 1 < right->n; j++) right->keys[j] = right->keys[j + 1];
        for (int j = 0; j < right->n; j++) right->kids[j] = right->kids[j + 1];
        right->kids[right->n] = nullptr;
        right->n--;
    } else {
        // Merge with a sibling, pulling the separator down from the parent.
        BNode* a = left ? left : c;
        BNode* b = left ? c : right;
        int sep = left ? idx - 1 : idx;
        a->keys[a->n] = parent->keys[sep];
        for (int j = 0; j < b->n; j++) a->keys[a->n + 1 + j] = b->keys[j];
        for (int j = 0; j <= b->n; j++) {
            a->kids[a->n + 1 + j] = b->kids[j];
            b->kids[j] = nullptr;
        }
        a->n += b->n + 1;
        b->n = 0;
        for (int j = sep; j + 1 < parent->n; j++) parent->keys[j] = parent->keys[j + 1];
        for (int j = sep + 1; j < parent->n; j++) parent->kids[j] = parent->kids[j + 1];
        parent->kids[parent->n] = nullptr;
        parent->n--;
        freeNode(b);
    }
}

void BPlusTree::removeRec(BNode* x, const std::string& key, const Posting* p, bool& removedKey) {
    if (x->leaf) {
        int pos = lowerBound(x, key);
        if (pos >= x->n || x->keys[pos] != key) return;
        PostingList& L = *x->lists[pos];
        if (p) {
            for (int i = 0; i < L.size(); i++)
                if (postingEq(L[i], *p)) {
                    L.removeAt(i);
                    break;
                }
            if (L.size() > 0) return;
        }
        delete x->lists[pos];
        for (int j = pos; j + 1 < x->n; j++) {
            x->keys[j] = x->keys[j + 1];
            x->lists[j] = x->lists[j + 1];
        }
        x->lists[x->n - 1] = nullptr;
        x->n--;
        removedKey = true;
        return;
    }
    int idx = upperBound(x, key);
    removeRec(x->kids[idx], key, p, removedKey);
    if (removedKey) fixChild(x, idx);
}

// After a key was deleted, a separator equal to it may remain on the search
// path; replace it with the smallest key of its right subtree.
void BPlusTree::fixSeparators(const std::string& key) {
    BNode* x = root;
    while (!x->leaf) {
        for (int i = 0; i < x->n; i++)
            if (x->keys[i] == key) x->keys[i] = minKey(x->kids[i + 1]);
        x = x->kids[upperBound(x, key)];
    }
}

void BPlusTree::remove(const std::string& key, const Posting& p) {
    bool removed = false;
    removeRec(root, key, &p, removed);
    if (!removed) return;
    if (!root->leaf && root->n == 0) {
        BNode* old = root;
        root = root->kids[0];
        old->kids[0] = nullptr;
        freeNode(old);
    }
    fixSeparators(key);
}

void BPlusTree::eraseKey(const std::string& key) {
    bool removed = false;
    removeRec(root, key, nullptr, removed);
    if (!removed) return;
    if (!root->leaf && root->n == 0) {
        BNode* old = root;
        root = root->kids[0];
        old->kids[0] = nullptr;
        freeNode(old);
    }
    fixSeparators(key);
}

const PostingList* BPlusTree::find(const std::string& key) const {
    BNode* x = root;
    while (!x->leaf) x = x->kids[upperBound(x, key)];
    int pos = lowerBound(x, key);
    if (pos < x->n && x->keys[pos] == key) return x->lists[pos];
    return nullptr;
}

void BPlusTree::collectPrefix(const std::string& prefix, PostingList& out) const {
    BNode* x = root;
    while (!x->leaf) x = x->kids[upperBound(x, prefix)];
    int pos = lowerBound(x, prefix);
    // Walk the leaves by their links while keys start with the prefix.
    while (x) {
        for (; pos < x->n; pos++) {
            const std::string& k = x->keys[pos];
            if (k.compare(0, prefix.size(), prefix) != 0) {
                if (k > prefix) goto done;
                continue;
            }
            for (int i = 0; i < x->lists[pos]->size(); i++) out.push((*x->lists[pos])[i]);
        }
        x = x->next;
        pos = 0;
    }
done:
    stableSort(out, postingLess);
    // Remove duplicates (a line can match several keys).
    int w = 0;
    for (int i = 0; i < out.size(); i++)
        if (w == 0 || !postingEq(out[w - 1], out[i])) out[w++] = out[i];
    while (out.size() > w) out.pop();
}

BNode* BPlusTree::firstLeaf() const {
    BNode* x = root;
    while (!x->leaf) x = x->kids[0];
    return x;
}

void BPlusTree::purgeFiles(const IdSet& files) {
    DynArray<std::string> emptyKeys;
    for (BNode* x = firstLeaf(); x; x = x->next) {
        for (int i = 0; i < x->n; i++) {
            PostingList& L = *x->lists[i];
            int w = 0;
            for (int j = 0; j < L.size(); j++)
                if (!files.has(L[j].file)) L[w++] = L[j];
            while (L.size() > w) L.pop();
            if (L.size() == 0) emptyKeys.push(x->keys[i]);
        }
    }
    for (int i = 0; i < emptyKeys.size(); i++) eraseKey(emptyKeys[i]);
}

void BPlusTree::copyFile(unsigned long long src, unsigned long long dst) {
    for (BNode* x = firstLeaf(); x; x = x->next) {
        for (int i = 0; i < x->n; i++) {
            PostingList& L = *x->lists[i];
            int n = L.size();
            for (int j = 0; j < n; j++)
                if (L[j].file == src) {
                    Posting p = {dst, L[j].line};
                    L.push(p);
                }
        }
    }
}

long BPlusTree::totalPostings() const {
    long t = 0;
    for (BNode* x = firstLeaf(); x; x = x->next)
        for (int i = 0; i < x->n; i++) t += x->lists[i]->size();
    return t;
}

int BPlusTree::keyCount() const {
    int t = 0;
    for (BNode* x = firstLeaf(); x; x = x->next) t += x->n;
    return t;
}

void BPlusTree::rebuildWithOrder(int newOrder) {
    BNode* oldRoot = root;
    BNode* leaf = firstLeaf();
    m = newOrder < 3 ? 3 : newOrder;
    root = newNode(true);
    for (BNode* x = leaf; x; x = x->next)
        for (int i = 0; i < x->n; i++)
            for (int j = 0; j < x->lists[i]->size(); j++) add(x->keys[i], (*x->lists[i])[j]);
    freeNode(oldRoot);
}

std::string BPlusTree::describe() const {
    std::string s;
    RingQueue<const BNode*> q;
    RingQueue<int> lv;
    q.push(root);
    lv.push(0);
    int curLevel = 0;
    while (!q.empty()) {
        const BNode* x = q.pop();
        int l = lv.pop();
        if (l != curLevel) {
            s += " |";
            curLevel = l;
        }
        if (!s.empty() && s[s.size() - 1] != ' ') s += " ";
        s += "[";
        for (int i = 0; i < x->n; i++) s += (i ? " " : "") + x->keys[i];
        s += "]";
        if (!x->leaf)
            for (int i = 0; i <= x->n; i++) {
                q.push(x->kids[i]);
                lv.push(l + 1);
            }
    }
    return s;
}

bool BPlusTree::verifyRec(const BNode* x, bool isRoot, int depth, int& leafDepth, const std::string* lo,
                          const std::string* hi, std::string& name, std::string& detail) const {
    for (int i = 0; i + 1 < x->n; i++)
        if (!(x->keys[i] < x->keys[i + 1])) {
            name = "bptree-order";
            detail = "keys \"" + x->keys[i] + "\" and \"" + x->keys[i + 1] + "\" out of order";
            return false;
        }
    for (int i = 0; i < x->n; i++) {
        if ((lo && x->keys[i] < *lo) || (hi && !(x->keys[i] < *hi))) {
            name = "bptree-order";
            detail = "key \"" + x->keys[i] + "\" outside its separator range";
            return false;
        }
    }
    if (x->leaf) {
        if (leafDepth < 0) leafDepth = depth;
        else if (leafDepth != depth) {
            name = "bptree-fill";
            detail = "leaves at different depths";
            return false;
        }
        if (x->n > maxLeafKeys() || (!isRoot && x->n < minLeafKeys())) {
            name = "bptree-fill";
            detail = "leaf with " + std::to_string(x->n) + " keys";
            return false;
        }
        for (int i = 0; i < x->n; i++) {
            const PostingList& L = *x->lists[i];
            if (L.size() == 0) {
                name = "bptree-postings";
                detail = "empty posting list for \"" + x->keys[i] + "\"";
                return false;
            }
            for (int j = 0; j + 1 < L.size(); j++)
                if (!postingLess(L[j], L[j + 1])) {
                    name = "bptree-postings";
                    detail = "posting list of \"" + x->keys[i] + "\" not sorted";
                    return false;
                }
        }
        return true;
    }
    int kids = x->n + 1;
    if (kids > m || (isRoot && kids < 2) || (!isRoot && kids < minKids())) {
        name = "bptree-fill";
        detail = "internal node with " + std::to_string(kids) + " children";
        return false;
    }
    for (int i = 0; i < x->n; i++) {
        if (minKey(x->kids[i + 1]) != x->keys[i]) {
            name = "bptree-order";
            detail = "stale separator \"" + x->keys[i] + "\"";
            return false;
        }
    }
    for (int i = 0; i <= x->n; i++) {
        const std::string* clo = i == 0 ? lo : &x->keys[i - 1];
        const std::string* chi = i == x->n ? hi : &x->keys[i];
        if (!verifyRec(x->kids[i], false, depth + 1, leafDepth, clo, chi, name, detail)) return false;
    }
    return true;
}

bool BPlusTree::verify(std::string& name, std::string& detail) const {
    int leafDepth = -1;
    if (!verifyRec(root, true, 0, leafDepth, nullptr, nullptr, name, detail)) return false;
    // Leaf links: following next pointers must visit keys in strictly
    // increasing order and reach every key of the tree.
    const std::string* prevKey = nullptr;
    int count = 0;
    for (BNode* x = firstLeaf(); x; x = x->next) {
        if (x != root && x->n == 0) {
            name = "bptree-links";
            detail = "empty leaf in the chain";
            return false;
        }
        for (int i = 0; i < x->n; i++) {
            if (prevKey && !(*prevKey < x->keys[i])) {
                name = "bptree-links";
                detail = "leaf chain out of order at \"" + x->keys[i] + "\"";
                return false;
            }
            prevKey = &x->keys[i];
            count++;
        }
    }
    // Count keys by descending: compare to the chain count.
    int treeCount = 0;
    Stack<const BNode*> st;
    st.push(root);
    while (!st.empty()) {
        const BNode* x = st.pop();
        if (x->leaf) treeCount += x->n;
        else
            for (int i = 0; i <= x->n; i++) st.push(x->kids[i]);
    }
    if (treeCount != count) {
        name = "bptree-links";
        detail = "leaf chain misses keys";
        return false;
    }
    return true;
}
