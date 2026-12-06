// unit_tests.cpp - unit tests for the hand-written foundations, checked
// against the worked examples of the specification.
// Build: g++ -std=c++17 -Wall -Wextra -O2 tests/unit_tests.cpp src/bptree.cpp -o unit_tests
#include <iostream>
#include <string>
#include "../src/avl.h"
#include "../src/bloom.h"
#include "../src/bptree.h"
#include "../src/ds.h"

static int g_fail = 0, g_pass = 0;
static void expect(bool ok, const std::string& what) {
    if (ok) g_pass++;
    else {
        g_fail++;
        std::cout << "FAIL: " << what << "\n";
    }
}

static void testDynArray() {
    DynArray<int> a;
    for (int i = 0; i < 4; i++) a.push(i);
    expect(a.capacity() == 4 && a.size() == 4, "dynarray capacity 4 size 4");
    a.push(4);  // full: doubles to 8, copies 4 items
    expect(a.capacity() == 8 && a.size() == 5 && a[4] == 4 && a[0] == 0, "dynarray doubles to 8");
    a.removeAt(0);
    expect(a[0] == 1 && a.size() == 4, "dynarray removeAt");
}

static void testRingQueue() {
    RingQueue<int> q;
    for (int i = 1; i <= 4; i++) q.push(i);
    q.pop();
    q.pop();
    q.push(5);
    q.push(6);  // wrapped: head = 2, slots [5 6 3 4]
    expect(q.get(0) == 3 && q.get(3) == 6, "ring get(i) counts from the front after wrap");
    q.push(7);  // full: grows to 8 in front-to-back order
    bool ok = q.size() == 5;
    for (int i = 0; i < 5; i++) ok = ok && q.get(i) == i + 3;
    expect(ok, "ring grows without overwriting, front-to-back order");
    expect(q.pop() == 3 && q.size() == 4, "ring pop");
}

static void testStack() {
    Stack<int> s;
    s.push(1);
    s.push(2);
    s.push(4);
    expect(s.pop() == 4 && s.pop() == 2 && s.pop() == 1 && s.empty(), "stack is LIFO");
}

static void testHashMap() {
    expect(hashId(1) == 2654435761u && hashId(9) == 2415085369u && hashId(10) == 774553834u,
           "integer hash values from the example");
    HashMap<unsigned long long, int, IdHash> m;
    unsigned long long ids[6] = {1, 2, 3, 4, 5, 9};
    for (int i = 0; i < 6; i++) m.put(ids[i], (int)ids[i]);
    expect(m.buckets() == 8, "6 entries / 8 buckets = 0.75: no rehash");
    m.put(10, 10);  // 7 / 8 > 0.75
    expect(m.buckets() == 16 && m.size() == 7, "rehash to 16 buckets at 7 entries");
    bool ok = true;
    for (int i = 0; i < 6; i++) ok = ok && m.find(ids[i]) && *m.find(ids[i]) == (int)ids[i];
    expect(ok && m.find(10), "all entries found after rehash");
    expect(m.erase(9) && !m.has(9) && m.size() == 6, "erase");
    expect(fnv1a("") == 2166136261u, "FNV-1a start value");
    StrSet set;
    set.put("spam", 1);
    expect(set.has("spam") && !set.has("scam"), "string exact set");
}

static bool scoreLess(const double& a, const double& b) { return a < b; }
static void testHeap() {
    MinHeap<double> h(3, scoreLess);
    double in[5] = {0.10, 0.71, 0.05, 0.40, 0.92};
    for (int i = 0; i < 5; i++) h.push(in[i]);
    double a = h.pop(), b = h.pop(), c = h.pop();
    expect(a == 0.40 && b == 0.71 && c == 0.92, "bounded heap keeps the top three");
}

struct F {
    std::string name, ext;
};
static bool extLess(const F& a, const F& b) { return compareNoCase(a.ext, b.ext) < 0; }
static bool extGreater(const F& a, const F& b) { return compareNoCase(a.ext, b.ext) > 0; }
static void testSort() {
    DynArray<F> v;
    F f1 = {"notes.txt", "txt"}, f2 = {"draft.txt", "txt"}, f3 = {"data.csv", "csv"}, f4 = {"todo.md", "md"};
    v.push(f1);
    v.push(f2);
    v.push(f3);
    v.push(f4);
    DynArray<F> asc = v;
    stableSort(asc, extLess);
    expect(asc[0].name == "data.csv" && asc[1].name == "todo.md" && asc[2].name == "notes.txt" &&
               asc[3].name == "draft.txt",
           "stable sort by extension keeps notes.txt ahead of draft.txt");
    DynArray<F> desc = v;
    stableSort(desc, extGreater);
    expect(desc[0].name == "notes.txt" && desc[1].name == "draft.txt", "descending keeps ties in order");
    expect(compareNoCase("Notes", "notes") == 0, "case-insensitive names");
}

static void testTokens() {
    DynArray<std::string> t;
    tokenize("Pay $5 by 5pm", t);
    expect(t.size() == 4 && t[3] == "5pm", "tokens: Pay $5 by 5pm");
    DynArray<std::string> t2;
    tokenize("Caf\xc3\xa9 au lait", t2);
    expect(t2.size() == 3 && t2[0] == "caf", "tokens: non-English letter separates");
}

static void testAvl() {
    TextState t;
    t.insertAfterId(1, 0, "A", "x");
    t.insertAfterId(2, 1, "B", "x");
    t.insertAfterId(3, 2, "C", "x");  // rotate left at A
    expect(t.tree.root->id == 2 && t.tree.root->sz == 3, "single left rotation makes B the root");
    expect(t.tree.select(3)->id == 3 && t.tree.rank(t.find(3)) == 3, "select(3) and rank(C)");
    TextState u;
    u.insertAfterId(1, 0, "A", "x");
    u.insertAfterId(3, 1, "C", "x");
    u.insertAfterId(2, 1, "B", "x");  // right-left double rotation
    expect(u.tree.root->id == 2 && u.tree.root->l->id == 1 && u.tree.root->r->id == 3, "double rotation");
    std::string n, d;
    expect(u.tree.verify(n, d), "tree valid after double rotation");
    TextState w;  // erase with a single rotation: lines A..E, delete E
    for (unsigned long long i = 1; i <= 5; i++) w.insertAfterId(i, i - 1, std::string(1, (char)('A' + i - 1)), "x");
    w.erase(5);
    expect(w.tree.verify(n, d) && w.lines() == 4 && w.tree.select(4)->id == 4, "erase rebalances");
    // erase a node with two children, many random operations
    TextState r;
    unsigned long long next = 1, state = 7;
    bool ok = true;
    for (int step = 0; step < 4000 && ok; step++) {
        state = (state * 1103515245ULL + 12345ULL) % 2147483648ULL;
        int lines = r.lines();
        if (lines == 0 || state % 3 != 0) {
            int pos = (int)(state % (unsigned long long)(lines + 1));
            LineNode* anchor = pos == 0 ? nullptr : r.tree.select(pos);
            r.insertAfterNode(next++, anchor, "t", "x");
        } else {
            LineNode* x = r.tree.select(1 + (int)(state % (unsigned long long)lines));
            r.erase(x->id);
        }
        ok = r.tree.verify(n, d);
    }
    expect(ok, "random inserts and erases keep the AVL tree valid");
    TextState c;
    c.copyFrom(r);
    expect(c.lines() == r.lines() && c.tree.verify(n, d), "deep copy");
}

static void testBPlus() {
    BPlusTree b(3);
    const char* keys[] = {"eggs", "flour", "honey", "milk", "nuts"};
    for (int i = 0; i < 5; i++) {
        Posting p = {1, (unsigned long long)i + 1};
        b.add(keys[i], p);
    }
    expect(b.describe() == "[honey] | [flour] [milk] | [eggs] [flour] [honey] [milk nuts]",
           "B+ order 3 inserts match the example: " + b.describe());
    std::string n, d;
    expect(b.verify(n, d), "B+ tree valid after splits");
    Posting e = {1, 1};
    b.remove("eggs", e);
    expect(b.describe() == "[honey milk] | [flour] [honey] [milk nuts]", "B+ merge example: " + b.describe());
    expect(b.verify(n, d), "B+ tree valid after merge");
    BPlusTree c(3);  // borrow example
    Posting p1 = {1, 1};
    c.add("eggs", p1);
    c.add("flour", p1);
    c.add("honey", p1);
    c.remove("eggs", p1);
    c.add("eggs", p1);  // leaves [eggs flour] [honey]
    c.remove("honey", p1);
    expect(c.describe() == "[flour] | [eggs] [flour]", "B+ borrow example: " + c.describe());
    PostingList out;
    b.collectPrefix("m", out);
    expect(out.size() == 1, "prefix scan");
    // stress: many adds and removes with order 3
    BPlusTree s(3);
    unsigned long long state = 3;
    bool ok = true;
    for (int i = 0; i < 6000 && ok; i++) {
        state = (state * 1103515245ULL + 12345ULL) % 2147483648ULL;
        std::string k = "k" + std::to_string(state % 300);
        Posting p = {state % 5, state % 7};
        if (state % 3 == 0) s.remove(k, p);
        else s.add(k, p);
        ok = s.verify(n, d);
    }
    expect(ok, "B+ stress keeps every invariant (" + n + " " + d + ")");
}

static void testBloom() {
    Bloom b(640, 7);
    for (int i = 0; i < 64; i++) b.add("w" + std::to_string(i));
    bool noFalseNeg = true;
    for (int i = 0; i < 64; i++) noFalseNeg = noFalseNeg && b.has("w" + std::to_string(i));
    expect(noFalseNeg, "bloom has no false negatives");
    expect(bloomPos(1000, 37, 1, 64) == 13 && bloomPos(1000, 37, 2, 64) == 50, "double hashing positions");
    Bloom o(640, 7);
    o.add("zzz");
    b.orWith(o);
    expect(b.has("zzz"), "bloom OR");
    CountingBloom c(16, 2);
    c.add("spam");
    c.add("scam");
    c.remove("spam");
    expect(c.mayContain("scam"), "counting bloom keeps scam after removing spam");
    CountingBloom s(4, 1);
    for (int i = 0; i < 40; i++) s.add("x");
    s.remove("x");
    expect(s.saturated() == 1 && s.mayContain("x"), "counter saturates at 15 and is never decremented");
}

int main() {
    testDynArray();
    testRingQueue();
    testStack();
    testHashMap();
    testHeap();
    testSort();
    testTokens();
    testAvl();
    testBPlus();
    testBloom();
    std::cout << g_pass << " passed, " << g_fail << " failed\n";
    return g_fail == 0 ? 0 : 1;
}
