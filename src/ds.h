// ds.h - hand-written foundation data structures for PaperTrail.
// Dynamic array, ring queue, stack, hash map, bounded min-heap, stable sort
// and the hash functions required by the specification (Section 3.3).
// No STL containers or algorithms are used anywhere in this project.
#pragma once
#include <string>

// Fixed-width unsigned types written with built-in types only
// (unsigned long long is at least 64 bits, unsigned int is 32 bits on the
// platforms this project targets; the static_asserts check this).
typedef unsigned long long u64;
typedef unsigned int u32;
typedef unsigned char u8;
static_assert(sizeof(u64) == 8, "u64 must be 64 bits");
static_assert(sizeof(u32) == 4, "u32 must be 32 bits");

// ---------------------------------------------------------------- hashing
// FNV-1a 32 bit: start 2166136261, XOR the byte, multiply by 16777619.
inline u32 fnv1a(const std::string& s) {
    u32 h = 2166136261u;
    for (size_t i = 0; i < s.size(); i++) {
        h ^= (u32)(unsigned char)s[i];
        h *= 16777619u;
    }
    return h;
}
// djb2: start 5381, h = h * 33 + byte (32 bit).
inline u32 djb2(const std::string& s) {
    u32 h = 5381u;
    for (size_t i = 0; i < s.size(); i++) h = h * 33u + (u32)(unsigned char)s[i];
    return h;
}
// Integer keys: (id * 2654435761) mod 2^32.
inline u32 hashId(u64 id) { return (u32)((id * 2654435761ULL) & 0xFFFFFFFFULL); }

struct IdHash {
    static u32 h(const u64& k) { return hashId(k); }
};
struct StrHash {
    static u32 h(const std::string& k) { return fnv1a(k); }
};

// ----------------------------------------------------------- dynamic array
// Doubles its capacity when full, so push is O(1) amortised.
template <class T>
class DynArray {
    T* d;
    int n;
    int cap;

public:
    DynArray() : d(nullptr), n(0), cap(0) {}
    DynArray(const DynArray& o) : d(nullptr), n(0), cap(0) { copyFrom(o); }
    DynArray& operator=(const DynArray& o) {
        if (this != &o) copyFrom(o);
        return *this;
    }
    ~DynArray() { delete[] d; }
    void copyFrom(const DynArray& o) {
        delete[] d;
        d = nullptr;
        n = 0;
        cap = 0;
        if (o.n > 0) {
            cap = o.n;
            d = new T[cap];
            for (int i = 0; i < o.n; i++) d[i] = o.d[i];
            n = o.n;
        }
    }
    int size() const { return n; }
    bool empty() const { return n == 0; }
    T& operator[](int i) { return d[i]; }
    const T& operator[](int i) const { return d[i]; }
    T& back() { return d[n - 1]; }
    void push(const T& v) {
        if (n == cap) grow();
        d[n++] = v;
    }
    T pop() { return d[--n]; }
    void clear() { n = 0; }
    void removeAt(int i) {
        for (int j = i; j + 1 < n; j++) d[j] = d[j + 1];
        n--;
    }
    void insertAt(int i, const T& v) {
        if (n == cap) grow();
        for (int j = n; j > i; j--) d[j] = d[j - 1];
        d[i] = v;
        n++;
    }
    int capacity() const { return cap; }

private:
    void grow() {
        int nc = cap == 0 ? 4 : cap * 2;
        T* nd = new T[nc];
        for (int i = 0; i < n; i++) nd[i] = d[i];
        delete[] d;
        d = nd;
        cap = nc;
    }
};

// -------------------------------------------------------------- ring queue
// Growable circular buffer. get(i) is the i-th item from the front.
template <class T>
class RingQueue {
    T* slots;
    int cap;
    int head;
    int n;

public:
    RingQueue() : slots(nullptr), cap(0), head(0), n(0) {}
    RingQueue(const RingQueue& o) : slots(nullptr), cap(0), head(0), n(0) { copyFrom(o); }
    RingQueue& operator=(const RingQueue& o) {
        if (this != &o) copyFrom(o);
        return *this;
    }
    ~RingQueue() { delete[] slots; }
    void copyFrom(const RingQueue& o) {
        delete[] slots;
        slots = nullptr;
        cap = 0;
        head = 0;
        n = 0;
        if (o.n > 0) {
            cap = o.n;
            slots = new T[cap];
            for (int i = 0; i < o.n; i++) slots[i] = o.get(i);
            n = o.n;
        }
    }
    int size() const { return n; }
    bool empty() const { return n == 0; }
    void push(const T& v) {
        if (n == cap) grow();
        slots[(head + n) % cap] = v;
        n++;
    }
    T pop() {
        T v = slots[head];
        head = (head + 1) % cap;
        n--;
        return v;
    }
    T& get(int i) { return slots[(head + i) % cap]; }
    const T& get(int i) const { return slots[(head + i) % cap]; }
    void clear() {
        head = 0;
        n = 0;
    }
    void swapWith(RingQueue& o) {
        T* ts = slots; slots = o.slots; o.slots = ts;
        int t = cap; cap = o.cap; o.cap = t;
        t = head; head = o.head; o.head = t;
        t = n; n = o.n; o.n = t;
    }

private:
    // Doubles the capacity and copies the items in front-to-back order.
    void grow() {
        int nc = cap == 0 ? 4 : cap * 2;
        T* ns = new T[nc];
        for (int i = 0; i < n; i++) ns[i] = slots[(head + i) % cap];
        delete[] slots;
        slots = ns;
        cap = nc;
        head = 0;
    }
};

// ------------------------------------------------------------------- stack
template <class T>
class Stack {
    DynArray<T> a;

public:
    void push(const T& v) { a.push(v); }
    T pop() { return a.pop(); }
    T& top() { return a.back(); }
    int size() const { return a.size(); }
    bool empty() const { return a.empty(); }
    void clear() { a.clear(); }
};

// ---------------------------------------------------------------- hash map
// Separate chaining; new entries go at the end of the chain. When
// size / buckets becomes strictly greater than 0.75 after an insert the
// buckets double and every entry is reinserted.
template <class K, class V, class H>
class HashMap {
    struct Node {
        K key;
        V val;
        Node* next;
    };
    Node** b;
    int nb;
    int n;

    void rehash(int newBuckets) {
        Node** nbk = new Node*[newBuckets]();
        Node** tails = new Node*[newBuckets]();
        for (int i = 0; i < nb; i++) {
            Node* x = b[i];
            while (x) {
                Node* nx = x->next;
                x->next = nullptr;
                int idx = (int)(H::h(x->key) % (u32)newBuckets);
                if (tails[idx]) tails[idx]->next = x;
                else nbk[idx] = x;
                tails[idx] = x;
                x = nx;
            }
        }
        delete[] b;
        delete[] tails;
        b = nbk;
        nb = newBuckets;
    }

public:
    HashMap() : b(new Node*[8]()), nb(8), n(0) {}
    HashMap(const HashMap&) = delete;
    HashMap& operator=(const HashMap&) = delete;
    ~HashMap() {
        clear();
        delete[] b;
    }
    void clear() {
        for (int i = 0; i < nb; i++) {
            Node* x = b[i];
            while (x) {
                Node* nx = x->next;
                delete x;
                x = nx;
            }
            b[i] = nullptr;
        }
        n = 0;
    }
    int size() const { return n; }
    int buckets() const { return nb; }
    V* find(const K& k) const {
        Node* x = b[H::h(k) % (u32)nb];
        while (x) {
            if (x->key == k) return &x->val;
            x = x->next;
        }
        return nullptr;
    }
    bool has(const K& k) const { return find(k) != nullptr; }
    // Inserts or overwrites. Returns true when a new entry was created.
    bool put(const K& k, const V& v) {
        int idx = (int)(H::h(k) % (u32)nb);
        Node* x = b[idx];
        Node* last = nullptr;
        while (x) {
            if (x->key == k) {
                x->val = v;
                return false;
            }
            last = x;
            x = x->next;
        }
        Node* nn = new Node{k, v, nullptr};
        if (last) last->next = nn;
        else b[idx] = nn;
        n++;
        if (n * 4 > nb * 3) rehash(nb * 2);
        return true;
    }
    bool erase(const K& k) {
        int idx = (int)(H::h(k) % (u32)nb);
        Node* x = b[idx];
        Node* prev = nullptr;
        while (x) {
            if (x->key == k) {
                if (prev) prev->next = x->next;
                else b[idx] = x->next;
                delete x;
                n--;
                return true;
            }
            prev = x;
            x = x->next;
        }
        return false;
    }
    // Visits every entry: f(key, value&).
    template <class F>
    void each(F f) const {
        for (int i = 0; i < nb; i++)
            for (Node* x = b[i]; x; x = x->next) f(x->key, x->val);
    }
    void swapWith(HashMap& o) {
        Node** tb = b; b = o.b; o.b = tb;
        int t = nb; nb = o.nb; o.nb = t;
        t = n; n = o.n; o.n = t;
    }
};

typedef HashMap<u64, int, IdHash> IdSet;          // exact set / small int map keyed by id
typedef HashMap<std::string, int, StrHash> StrSet; // exact set / small int map keyed by string

// ------------------------------------------------------------ bounded heap
// Keeps the k largest items seen so far; the root is the smallest of them.
// less(a, b) says that a is smaller than b. A new item replaces the root only
// if the root is strictly smaller than the item.
template <class T>
class MinHeap {
    DynArray<T> a;
    int k;
    bool (*lessFn)(const T&, const T&);

    void up(int i) {
        while (i > 0) {
            int p = (i - 1) / 2;
            if (lessFn(a[i], a[p])) {
                T t = a[i]; a[i] = a[p]; a[p] = t;
                i = p;
            } else break;
        }
    }
    void down(int i) {
        int sz = a.size();
        for (;;) {
            int l = 2 * i + 1, r = l + 1, m = i;
            if (l < sz && lessFn(a[l], a[m])) m = l;
            if (r < sz && lessFn(a[r], a[m])) m = r;
            if (m == i) break;
            T t = a[i]; a[i] = a[m]; a[m] = t;
            i = m;
        }
    }

public:
    MinHeap(int kk, bool (*lf)(const T&, const T&)) : k(kk), lessFn(lf) {}
    int size() const { return a.size(); }
    void push(const T& v) {
        if (a.size() < k) {
            a.push(v);
            up(a.size() - 1);
        } else if (k > 0 && lessFn(a[0], v)) {
            a[0] = v;
            down(0);
        }
    }
    T pop() {
        T top = a[0];
        T last = a.pop();
        if (a.size() > 0) {
            a[0] = last;
            down(0);
        }
        return top;
    }
};

// -------------------------------------------------------------- stable sort
// Merge sort. lessFn(a, b) is a strict "a goes before b". Equal items keep
// their previous order because an item from the right run is only taken when
// it is strictly less than the item from the left run.
template <class T, class Less>
void mergeSortRange(DynArray<T>& a, DynArray<T>& tmp, int lo, int hi, Less lessFn) {
    if (hi - lo < 2) return;
    int mid = (lo + hi) / 2;
    mergeSortRange(a, tmp, lo, mid, lessFn);
    mergeSortRange(a, tmp, mid, hi, lessFn);
    int i = lo, j = mid, k = lo;
    while (i < mid && j < hi) {
        if (lessFn(a[j], a[i])) tmp[k++] = a[j++];
        else tmp[k++] = a[i++];
    }
    while (i < mid) tmp[k++] = a[i++];
    while (j < hi) tmp[k++] = a[j++];
    for (int x = lo; x < hi; x++) a[x] = tmp[x];
}
template <class T, class Less>
void stableSort(DynArray<T>& a, Less lessFn) {
    DynArray<T> tmp;
    for (int i = 0; i < a.size(); i++) tmp.push(a[i]);
    mergeSortRange(a, tmp, 0, a.size(), lessFn);
}

// --------------------------------------------------------- string helpers
inline char lowerChar(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c; }
inline bool isAlnumAscii(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}
inline std::string toLower(const std::string& s) {
    std::string r = s;
    for (size_t i = 0; i < r.size(); i++) r[i] = lowerChar(r[i]);
    return r;
}
// Case-insensitive three-way compare (names compare case-insensitively).
inline int compareNoCase(const std::string& a, const std::string& b) {
    size_t n = a.size() < b.size() ? a.size() : b.size();
    for (size_t i = 0; i < n; i++) {
        char x = lowerChar(a[i]), y = lowerChar(b[i]);
        if (x != y) return x < y ? -1 : 1;
    }
    if (a.size() == b.size()) return 0;
    return a.size() < b.size() ? -1 : 1;
}
// Splits a line into tokens: maximal runs of ASCII letters and digits, lowercased.
inline void tokenize(const std::string& s, DynArray<std::string>& out) {
    size_t i = 0;
    while (i < s.size()) {
        if (isAlnumAscii(s[i])) {
            size_t j = i;
            std::string t;
            while (j < s.size() && isAlnumAscii(s[j])) {
                t += lowerChar(s[j]);
                j++;
            }
            out.push(t);
            i = j;
        } else i++;
    }
}
// Distinct tokens of a line, in order of first appearance.
inline void distinctTokens(const std::string& s, DynArray<std::string>& out) {
    DynArray<std::string> all;
    tokenize(s, all);
    for (int i = 0; i < all.size(); i++) {
        bool seen = false;
        for (int j = 0; j < out.size() && !seen; j++)
            if (out[j] == all[i]) seen = true;
        if (!seen) out.push(all[i]);
    }
}
