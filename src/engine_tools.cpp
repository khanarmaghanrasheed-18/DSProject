// engine_tools.cpp - similarity checker, false-positive experiment,
// invariant checker, seeded fuzzer, scripts and the B+ tree order switch.
#include <fstream>
#include <iostream>
#include "engine.h"

static bool parseCount(const std::string& s, long& v) {
    if (s.empty() || s.size() > 9) return false;
    v = 0;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] < '0' || s[i] > '9') return false;
        v = v * 10 + (s[i] - '0');
    }
    return true;
}

// ------------------------------------------------------------ similarity
namespace {
struct DocShingles {
    Doc* doc;
    DynArray<std::string> list;  // distinct shingles
    StrSet exact;
    Bloom* bloom;
};
struct PairScore {
    long num, den;      // Bloom estimate (larger direction)
    long exNum, exDen;  // exact value (larger direction)
    int visit;
    int a, b;
};
// Smaller = lower estimate; among equal estimates the pair visited later.
bool pairLess(const PairScore& x, const PairScore& y) {
    long l = x.num * y.den, r = y.num * x.den;
    if (l != r) return l < r;
    return x.visit > y.visit;
}
long roundPercent(long num, long den) { return den == 0 ? 0 : (200 * num + den) / (2 * den); }
// Larger of two fractions.
void maxFrac(long n1, long d1, long n2, long d2, long& n, long& d) {
    if (n1 * d2 >= n2 * d1) { n = n1; d = d1; }
    else { n = n2; d = d2; }
}
}  // namespace

void Engine::cmdSimilar(const DynArray<std::string>& a) {
    long k, thr = 80;
    if (!parseCount(a[0], k) || k < 1 || (a.size() == 2 && (!parseCount(a[1], thr) || thr > 100))) {
        err("usage: similar <k> [percent]");
        return;
    }
    // Shingles of every live document with at least 3 tokens.
    DynArray<DocShingles*> ds;
    for (int i = 0; i < docs.size(); i++) {
        Doc* d = docs[i];
        if (d->binned) continue;
        DynArray<std::string> toks;
        for (LineNode* x = d->text.tree.first(); x; x = LineTree::next(x)) tokenize(x->text, toks);
        if (toks.size() < SHINGLE_W) continue;
        DocShingles* s = new DocShingles;
        s->doc = d;
        for (int t = 0; t + SHINGLE_W <= toks.size(); t++) {
            std::string sh = toks[t] + " " + toks[t + 1] + " " + toks[t + 2];
            if (s->exact.put(sh, 1)) s->list.push(sh);
        }
        s->bloom = new Bloom((unsigned long long)s->list.size() * 10, 7);  // m = 10n, k = 7
        for (int t = 0; t < s->list.size(); t++) s->bloom->add(s->list[t]);
        ds.push(s);
    }
    MinHeap<PairScore> heap((int)k, pairLess);
    int visit = 0;
    for (int i = 0; i < ds.size(); i++)
        for (int j = i + 1; j < ds.size(); j++) {
            DocShingles* A = ds[i];
            DocShingles* B = ds[j];
            long ab = 0, ba = 0, eab = 0, eba = 0;
            for (int t = 0; t < A->list.size(); t++) {
                if (B->bloom->has(A->list[t])) ab++;
                if (B->exact.has(A->list[t])) eab++;
            }
            for (int t = 0; t < B->list.size(); t++) {
                if (A->bloom->has(B->list[t])) ba++;
                if (A->exact.has(B->list[t])) eba++;
            }
            PairScore p;
            maxFrac(ab, A->list.size(), ba, B->list.size(), p.num, p.den);
            maxFrac(eab, A->list.size(), eba, B->list.size(), p.exNum, p.exDen);
            p.visit = visit++;
            p.a = i;
            p.b = j;
            if (p.num * 100 >= thr * p.den) heap.push(p);
        }
    DynArray<PairScore> best;
    while (heap.size() > 0) best.push(heap.pop());
    if (best.size() == 0) *out << "no pairs at or above " << thr << "%\n";
    else {
        *out << "rank A B bloom exact note\n";
        int rank = 1;
        for (int i = best.size() - 1; i >= 0; i--) {
            const PairScore& p = best[i];
            Doc* A = ds[p.a]->doc;
            Doc* B = ds[p.b]->doc;
            *out << rank++ << " " << displayName(A) << " " << displayName(B) << " " << roundPercent(p.num, p.den) << "% "
                 << roundPercent(p.exNum, p.exDen) << "%";
            Commit* l = findLCA(A->head, B->head);
            if (l) *out << " fork-related (LCA c" << l->id << ")";
            *out << "\n";
        }
    }
    for (int i = 0; i < ds.size(); i++) {
        delete ds[i]->bloom;
        delete ds[i];
    }
}

// ------------------------------------------------------------ fptest
// e^x without <cmath>: halve x until it is small, sum the Taylor series,
// then square the result back up (e^x = (e^(x/2^s))^(2^s)).
static double expApprox(double x) {
    int s = 0;
    while (x > 0.5 || x < -0.5) {
        x /= 2;
        s++;
    }
    double term = 1, sum = 1;
    for (int i = 1; i < 30; i++) {
        term *= x / i;
        sum += term;
    }
    while (s-- > 0) sum *= sum;
    return sum;
}
// base^e for a non-negative integer exponent (square-and-multiply).
static double powInt(double base, long e) {
    double r = 1;
    while (e > 0) {
        if (e & 1) r *= base;
        base *= base;
        e >>= 1;
    }
    return r;
}
// A percentage with exactly two decimals, rounded half up (e.g. "0.82").
static std::string twoDecimals(double v) {
    long long c = (long long)(v * 100 + 0.5);
    std::string frac = std::to_string(c % 100);
    if (frac.size() < 2) frac = "0" + frac;
    return std::to_string(c / 100) + "." + frac;
}

void Engine::cmdFptest(const DynArray<std::string>& a) {
    long m, k, n;
    bool counting = a[0] == "counting";
    if ((a[0] != "bloom" && !counting) || !parseCount(a[1], m) || !parseCount(a[2], k) || !parseCount(a[3], n) ||
        m < 1 || k < 1) {
        err("usage: fptest <bloom|counting> <m> <k> <n>");
        return;
    }
    long hits = 0;
    unsigned long long sat = 0;
    if (!counting) {
        Bloom b((unsigned long long)m, (int)k);
        for (long i = 0; i < n; i++) b.add("w" + std::to_string(i));
        for (long i = 0; i < 10000; i++)
            if (b.has("x" + std::to_string(i))) hits++;
    } else {
        CountingBloom b((unsigned long long)m, (int)k);
        for (long i = 0; i < n; i++) b.add("w" + std::to_string(i));
        for (long i = 0; i < 10000; i++)
            if (b.mayContain("x" + std::to_string(i))) hits++;
        sat = b.saturated();
    }
    double formula = powInt(1.0 - expApprox(-(double)k * (double)n / (double)m), k) * 100.0;
    *out << "fptest " << a[0] << " m=" << m << " k=" << k << " n=" << n << "\n";
    *out << "formula : " << twoDecimals(formula) << "% (1 - e^(-kn/m))^k\n";
    *out << "measured : " << twoDecimals(hits / 100.0) << "% (" << hits
         << " of 10000 queries answered \"probably present\")\n";
    if (counting) *out << "saturated counters: " << sat << "\n";
}

// ------------------------------------------------------------ check, run, bporder
void Engine::cmdCheck(const std::string& a) {
    if (a == "on") {
        checking = true;
        checkedCount = 0;
    } else if (a == "off") {
        *out << "invariants: all ok (checked after " << checkedCount << " commands)\n";
        checking = false;
    } else err("usage: check on|off");
}

void Engine::cmdRun(const std::string& file) {
    if (runDepth >= 8) { err("scripts nested too deeply"); return; }
    std::ifstream f(file.c_str());
    if (!f) { err("cannot open " + file); return; }
    runDepth++;
    runStream(f, true, false);
    runDepth--;
}

void Engine::cmdBporder(const std::string& s) {
    long m;
    if (!parseCount(s, m) || m < 3 || m > 64) { err("usage: bporder <m> (3 to 64)"); return; }
    index->rebuildWithOrder((int)m);
}

// ------------------------------------------------------------ invariants
static bool sameEdges(const DynArray<Edge>& a, const DynArray<Edge>& b) {
    if (a.size() != b.size()) return false;
    for (int i = 0; i < a.size(); i++) {
        int j = DocGraph::findEdge(b, a[i].other);
        if (j < 0 || b[j].count != a[i].count) return false;
    }
    return true;
}
static bool sameUnres(const DynArray<Unresolved>& a, const DynArray<Unresolved>& b) {
    if (a.size() != b.size()) return false;
    for (int i = 0; i < a.size(); i++) {
        bool ok = false;
        for (int j = 0; j < b.size() && !ok; j++) ok = b[j].path == a[i].path && b[j].count == a[i].count;
        if (!ok) return false;
    }
    return true;
}

bool Engine::checkInvariants(std::string& name, std::string& detail) {
    // AVL trees and LineID maps.
    for (int i = 0; i < docs.size(); i++) {
        Doc* d = docs[i];
        if (!d->text.tree.verify(name, detail)) {
            detail = d->node->name + ", " + detail;
            return false;
        }
        int cnt = 0;
        for (LineNode* x = d->text.tree.first(); x; x = LineTree::next(x)) {
            cnt++;
            if (d->text.find(x->id) != x) {
                name = "lineid-map";
                detail = d->node->name + ", L" + std::to_string(x->id) + " missing from the map";
                return false;
            }
        }
        if (cnt != d->text.map.size()) {
            name = "lineid-map";
            detail = d->node->name + ", map has " + std::to_string(d->text.map.size()) + " entries for " +
                     std::to_string(cnt) + " lines";
            return false;
        }
    }
    // Commit DAG: depths (which also rules out cycles), reference counts, heads.
    IdSet refsExpected;
    bool bad = false;
    commits.each([&](const unsigned long long&, Commit*& c) {
        if (!refsExpected.has(c->id)) refsExpected.put(c->id, 0);
        Commit* ps[2] = {c->p1, c->p2};
        int dp = -1;
        for (int k = 0; k < 2; k++) {
            if (!ps[k]) continue;
            if (ps[k]->depth > dp) dp = ps[k]->depth;
            int* r = refsExpected.find(ps[k]->id);
            if (r) (*r)++;
            else refsExpected.put(ps[k]->id, 1);
            if (!commits.has(ps[k]->id) && !bad) {
                bad = true;
                name = "dag-acyclic";
                detail = "c" + std::to_string(c->id) + " has a freed parent";
            }
        }
        if (c->depth != dp + 1 && !bad) {
            bad = true;
            name = "dag-depth";
            detail = "c" + std::to_string(c->id) + " has depth " + std::to_string(c->depth);
        }
    });
    if (bad) return false;
    for (int i = 0; i < docs.size(); i++) {
        Commit** h = commits.find(docs[i]->head->id);
        if (!h || *h != docs[i]->head) {
            name = "dag-head";
            detail = docs[i]->node->name + " has a missing head";
            return false;
        }
        (*refsExpected.find(docs[i]->head->id))++;
    }
    commits.each([&](const unsigned long long&, Commit*& c) {
        int e = *refsExpected.find(c->id);
        if (e != c->refs && !bad) {
            bad = true;
            name = "dag-refcount";
            detail = "c" + std::to_string(c->id) + " has " + std::to_string(c->refs) + " references, expected " +
                     std::to_string(e);
        }
    });
    if (bad) return false;
    // B+ tree structure.
    if (!index->verify(name, detail)) return false;
    // Saved text: replaying the first-parent chain must give the working text
    // with staged ops undone. Every saved token must be posted and must pass
    // the head Bloom filter.
    long expectedPostings = 0;
    DocGraph L2, E2;
    for (int i = 0; i < docs.size(); i++)
        if (!docs[i]->binned) {
            L2.addVertex(docs[i]->fileId);
            E2.addVertex(docs[i]->fileId);
        }
    for (int i = 0; i < docs.size(); i++) {
        Doc* d = docs[i];
        TextState saved, replay;
        savedText(d, saved);
        replayChain(d->head, replay);
        LineNode* x = saved.tree.first();
        LineNode* y = replay.tree.first();
        for (; x && y; x = LineTree::next(x), y = LineTree::next(y))
            if (x->id != y->id || x->text != y->text || x->author != y->author) break;
        if (x || y) {
            name = "dag-replay";
            detail = d->node->name + ", replaying c" + std::to_string(d->head->id) + " differs from the saved text";
            return false;
        }
        std::string folder = pathOf(d->node->parent);
        for (x = saved.tree.first(); x; x = LineTree::next(x)) {
            DynArray<std::string> toks;
            distinctTokens(x->text, toks);
            for (int t = 0; t < toks.size(); t++) {
                expectedPostings++;
                const PostingList* L = index->find(toks[t]);
                bool found = false;
                if (L)
                    for (int j = 0; j < L->size() && !found; j++)
                        found = (*L)[j].file == d->fileId && (*L)[j].line == x->id;
                if (!found) {
                    name = "index-posting";
                    detail = "\"" + toks[t] + "\" lacks (F" + std::to_string(d->fileId) + ",L" + std::to_string(x->id) + ")";
                    return false;
                }
                if (!d->head->bloom->has(toks[t])) {
                    name = "bloom-false-negative";
                    detail = d->node->name + ", c" + std::to_string(d->head->id) + " rejects \"" + toks[t] + "\"";
                    return false;
                }
            }
            if (!d->binned) {
                DynArray<RefTok> refs;
                scanRefs(x->text, folder, refs);
                for (int r = 0; r < refs.size(); r++) {
                    DocGraph& G = refs[r].embed ? E2 : L2;
                    unsigned long long t = liveDocAt(refs[r].path);
                    if (t) G.bumpEdge(d->fileId, t, 1);
                    else G.bumpUnresolved(d->fileId, refs[r].path, 1);
                }
            }
        }
    }
    if (index->totalPostings() != expectedPostings) {
        name = "index-posting";
        detail = std::to_string(index->totalPostings()) + " postings, expected " + std::to_string(expectedPostings);
        return false;
    }
    // Graphs equal graphs rebuilt from the saved text.
    for (int g = 0; g < 2; g++) {
        DocGraph& A = g == 0 ? links : embeds;
        DocGraph& B = g == 0 ? L2 : E2;
        const char* gname = g == 0 ? "link-graph" : "embed-graph";
        for (int i = 0; i < A.verts.size(); i++)
            if (!B.get(A.verts[i]->file)) {
                name = gname;
                detail = "vertex F" + std::to_string(A.verts[i]->file) + " is not a live document";
                return false;
            }
        for (int i = 0; i < B.verts.size(); i++) {
            Vertex* vb = B.verts[i];
            Vertex* va = A.get(vb->file);
            bool ok = va && sameEdges(va->out, vb->out) && sameEdges(va->in, vb->in) && sameUnres(va->unres, vb->unres);
            if (!va && vb->out.size() == 0 && vb->in.size() == 0 && vb->unres.size() == 0) ok = true;
            if (!ok) {
                name = gname;
                detail = "edges of " + (*files.find(vb->file))->node->name + " differ from the saved text";
                return false;
            }
        }
    }
    DynArray<unsigned long long> cyc;
    if (embeds.findCycle(cyc)) {
        name = "embed-cycle";
        detail = cycleString(cyc);
        return false;
    }
    // Blocklist: every blocked word has all k counters above 0, none above 15.
    blockSet.each([&](const std::string& w, int&) {
        if (!bad && !block->mayContain(w)) {
            bad = true;
            name = "blocklist";
            detail = "\"" + w + "\" has a zero counter";
        }
    });
    if (bad) return false;
    for (unsigned long long i = 0; i < block->size(); i++)
        if (block->counter(i) > 15) {
            name = "blocklist";
            detail = "counter " + std::to_string(i) + " above 15";
            return false;
        }
    return true;
}

// ------------------------------------------------------------ fuzzer
// state = (state * 1103515245 + 12345) mod 2^31
unsigned long long Engine::fuzzNext() {
    fuzzState = (fuzzState * 1103515245ULL + 12345ULL) % 2147483648ULL;
    return fuzzState;
}

static const char* FZ_WORDS[] = {"eggs", "flour", "honey", "milk", "spam", "maple", "syrup", "the",
                                 "quick", "brown", "fox", "pan", "cake", "serve", "with", "Room", "101"};
static const int FZ_NWORDS = 17;
static const char* FZ_AUTHORS[] = {"alice", "bob", "carol"};

std::string Engine::fuzzText() {
    int n = 1 + fuzzRange(6);
    std::string s;
    for (int i = 0; i < n; i++) {
        if (i) s += " ";
        int r = fuzzRange(100);
        if (r < 8) s += "[[d" + std::to_string(fuzzRange(8)) + ".txt]]";
        else if (r < 11) s += "{{embed:d" + std::to_string(fuzzRange(8)) + ".txt}}";
        else s += FZ_WORDS[fuzzRange(FZ_NWORDS)];
    }
    return s;
}

// Generates one random but valid command for the current state.
std::string Engine::fuzzCommand() {
    DynArray<Doc*> here;
    DynArray<Node*> subfolders;
    for (int i = 0; i < cwd->kids.size(); i++) {
        if (cwd->kids[i]->folder) subfolders.push(cwd->kids[i]);
        else here.push(cwd->kids[i]->doc);
    }
    std::string au = FZ_AUTHORS[fuzzRange(3)];
    int r = fuzzRange(100);
    if (!cur && r < 60) {
        if (here.size() > 0 && fuzzRange(4) != 0) return "open " + here[fuzzRange(here.size())]->node->name;
        r = 0;
    }
    // a document name not yet used in this folder (most of the time)
    auto freshName = [&](const std::string& base) {
        std::string nm = base + std::to_string(fuzzRange(40)) + ".txt";
        for (int tries = 0; tries < 40 && findChild(cwd, nm); tries++)
            nm = base + std::to_string(fuzzRange(40)) + ".txt";
        return nm;
    };
    if (r < 6) {
        if (docs.size() >= MAX_DOCS - 2) return bin.size() > 0 ? "emptybin" : "ls";
        return "new " + freshName("d");
    }
    if (r < 10) {
        if (here.size() == 0) return "new " + freshName("d");
        return "open " + here[fuzzRange(here.size())]->node->name;
    }
    if (!cur) return "ls";
    int lines = cur->text.lines();
    if (r < 28) return "as " + au + " add \"" + fuzzText() + "\"";
    if (r < 35) return "as " + au + " insert " + std::to_string(1 + fuzzRange(lines + 1)) + " \"" + fuzzText() + "\"";
    if (r < 42 && lines > 0) return "as " + au + " edit " + std::to_string(1 + fuzzRange(lines)) + " \"" + fuzzText() + "\"";
    if (r < 48 && lines > 0) return "as " + au + " delete " + std::to_string(1 + fuzzRange(lines));
    // a long staged queue usually means a save keeps being rejected (embed cycle)
    if (r < 56) return cur->staged.size() > 8 ? "discard" : "save";
    if (r < 58) return "discard";
    if (r < 63) {
        if (cur->staged.size() > 0) return "save";
        if (docs.size() >= MAX_DOCS - 2) return "log";
        return "fork " + cur->node->name + " " + freshName("f");
    }
    if (r < 72) {
        if (cur->staged.size() > 0) return "save";
        // prefer documents that share history with the current one
        DynArray<Doc*> related;
        for (int i = 0; i < here.size(); i++)
            if (here[i] != cur && findLCA(here[i]->head, cur->head)) related.push(here[i]);
        if (related.size() == 0) return "show";
        Doc* other = related[fuzzRange(related.size())];
        if (other->staged.size() > 0) return "open " + other->node->name;
        return "merge " + other->node->name + " into " + cur->node->name;
    }
    if (r < 74) {
        int c = fuzzRange(4);
        if (c == 0) return "mkdir f" + std::to_string(fuzzRange(3));
        if (c == 1 && subfolders.size() > 0) return "cd " + subfolders[fuzzRange(subfolders.size())]->name;
        if (c == 2 && cwd != root) return "cd ..";
        return "cd /";
    }
    if (r < 75) return std::string(cur->starred ? "unstar " : "star ") + cur->node->name;
    if (r < 78) {
        if (here.size() == 0) return "bin";
        Doc* d = here[fuzzRange(here.size())];
        if (d->staged.size() > 0) return d == cur ? "save" : "open " + d->node->name;
        return "rm " + d->node->name;
    }
    if (r < 80) {
        if (bin.size() == 0) return "bin";
        if (fuzzRange(3) == 0) return "emptybin";
        return "restore " + std::to_string(bin[fuzzRange(bin.size())].number);
    }
    if (r < 83) return "as " + au + " embed d" + std::to_string(fuzzRange(8)) + ".txt";
    if (r < 85) {
        std::string w = FZ_WORDS[fuzzRange(FZ_NWORDS)];
        return (fuzzRange(2) == 0 ? "block " : "unblock ") + w;
    }
    switch (fuzzRange(17)) {
        case 0: return std::string("search ") + FZ_WORDS[fuzzRange(FZ_NWORDS)];
        case 1: return std::string("search ") + std::string(FZ_WORDS[fuzzRange(FZ_NWORDS)]).substr(0, 2) + "*";
        case 2: return "show";
        case 3: return "log";
        case 4: return "ls size desc";
        case 5: return "similar 3 50";
        case 6: return "backlinks";
        case 7: return "related 2";
        case 8: return "broken";
        case 9: return "orphans";
        case 10: return here.size() > 0 ? "common " + cur->node->name + " " + here[fuzzRange(here.size())]->node->name : "ls";
        case 11: return "view c" + std::to_string(cur->head->id);
        case 12: return "pwd";
        case 13: return "props " + cur->node->name;
        case 14: return "authors";
        case 15: return "blocked";
        default: return "ls ext asc";
    }
}

namespace {
// A stream buffer that throws away everything (fuzz runs print only a summary).
class NullBuf : public std::streambuf {
protected:
    int overflow(int c) override { return c; }
    std::streamsize xsputn(const char*, std::streamsize n) override { return n; }
};
}  // namespace

void Engine::cmdFuzz(const std::string& seedS, const std::string& countS) {
    long seed, count;
    if (!parseCount(seedS, seed) || !parseCount(countS, count)) { err("usage: fuzz <seed> <count>"); return; }
    std::string fname = "fuzz_" + seedS + ".txt";
    std::ofstream file(fname.c_str());
    if (!file) { err("cannot write " + fname); return; }
    // start from an empty engine
    freeAll();
    resetState();
    stampCounter = 0;
    NullBuf nb;
    std::ostream nullOut(&nb);
    std::ostream* savedOut = out;
    out = &nullOut;
    fuzzMode = true;
    fuzzFile = &file;
    fuzzState = (unsigned long long)seed % 2147483648ULL;
    const char* setup[2] = {"bporder 3", "check on"};  // B+ order 3 forces many splits and merges
    for (int i = 0; i < 2; i++) {
        file << setup[i] << "\n" << std::flush;
        execute(setup[i]);
    }
    long ran = 0;
    for (; ran < count && !stopped; ran++) {
        std::string c = fuzzCommand();
        file << c << "\n" << std::flush;  // written as generated
        execute(c);
    }
    fuzzMode = false;
    fuzzFile = nullptr;
    out = savedOut;
    if (stopped) {
        *out << "fuzz " << seedS << ": stopped after " << ran << " commands, written to " << fname << "\n";
        checking = false;
        return;
    }
    *out << "fuzz " << seedS << ": " << ran << " commands run, written to " << fname << "\n";
    finish();
}
