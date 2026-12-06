// graph.h - directed document graph used twice: for [[links]] and for
// {{embed:...}} edges. Every vertex has an outgoing and an incoming
// adjacency list (dynamic arrays of (other FileID, count)) kept in the order
// the edges were first created, plus a list of unresolved references.
#pragma once
#include "ds.h"

struct Edge {
    unsigned long long other;
    int count;
};
struct Unresolved {
    std::string path;  // absolute path of the missing target
    int count;
};
struct Vertex {
    unsigned long long file;
    DynArray<Edge> out;
    DynArray<Edge> in;
    DynArray<Unresolved> unres;
};

class DocGraph {
public:
    DynArray<Vertex*> verts;  // in creation order
    HashMap<unsigned long long, Vertex*, IdHash> byFile;

    DocGraph() {}
    DocGraph(const DocGraph&) = delete;
    DocGraph& operator=(const DocGraph&) = delete;
    ~DocGraph() { clear(); }

    void clear() {
        for (int i = 0; i < verts.size(); i++) delete verts[i];
        verts.clear();
        byFile.clear();
    }
    Vertex* get(unsigned long long f) const {
        Vertex** v = byFile.find(f);
        return v ? *v : nullptr;
    }
    Vertex* addVertex(unsigned long long f) {
        Vertex* v = get(f);
        if (v) return v;
        v = new Vertex;
        v->file = f;
        verts.push(v);
        byFile.put(f, v);
        return v;
    }
    // Deep copy of another graph (used to try a change and roll it back).
    void copyFrom(const DocGraph& o) {
        clear();
        for (int i = 0; i < o.verts.size(); i++) {
            Vertex* v = new Vertex;
            v->file = o.verts[i]->file;
            v->out = o.verts[i]->out;
            v->in = o.verts[i]->in;
            v->unres = o.verts[i]->unres;
            verts.push(v);
            byFile.put(v->file, v);
        }
    }
    void swapWith(DocGraph& o) {
        DynArray<Vertex*> t = verts;
        verts = o.verts;
        o.verts = t;
        byFile.swapWith(o.byFile);
    }

    static int findEdge(const DynArray<Edge>& a, unsigned long long other) {
        for (int i = 0; i < a.size(); i++)
            if (a[i].other == other) return i;
        return -1;
    }
    int edgeCount(unsigned long long src, unsigned long long dst) const {
        Vertex* v = get(src);
        if (!v) return 0;
        int i = findEdge(v->out, dst);
        return i < 0 ? 0 : v->out[i].count;
    }
    // Adds delta to the edge src -> dst. The edge is created when it first
    // appears and removed when its count reaches 0.
    void bumpEdge(unsigned long long src, unsigned long long dst, int delta) {
        Vertex* a = addVertex(src);
        Vertex* b = addVertex(dst);
        bumpList(a->out, dst, delta);
        bumpList(b->in, src, delta);
    }
    void bumpUnresolved(unsigned long long src, const std::string& path, int delta) {
        Vertex* a = addVertex(src);
        for (int i = 0; i < a->unres.size(); i++)
            if (a->unres[i].path == path) {
                a->unres[i].count += delta;
                if (a->unres[i].count <= 0) a->unres.removeAt(i);
                return;
            }
        if (delta > 0) {
            Unresolved u = {path, delta};
            a->unres.push(u);
        }
    }
    // Removes a vertex and every edge touching it.
    void removeVertex(unsigned long long f) {
        Vertex* v = get(f);
        if (!v) return;
        for (int i = 0; i < v->out.size(); i++) {
            Vertex* t = get(v->out[i].other);
            if (t && t != v) {
                int j = findEdge(t->in, f);
                if (j >= 0) t->in.removeAt(j);
            }
        }
        for (int i = 0; i < v->in.size(); i++) {
            Vertex* s = get(v->in[i].other);
            if (s && s != v) {
                int j = findEdge(s->out, f);
                if (j >= 0) s->out.removeAt(j);
            }
        }
        for (int i = 0; i < verts.size(); i++)
            if (verts[i] == v) {
                verts.removeAt(i);
                break;
            }
        byFile.erase(f);
        delete v;
    }

    // Iterative DFS with an explicit stack from `from` looking for `target`.
    // On success fills path with the vertices from `from` to `target`.
    bool findPath(unsigned long long from, unsigned long long target, DynArray<unsigned long long>& path) const {
        path.clear();
        IdSet visited;
        Stack<unsigned long long> vs;
        Stack<int> idx;  // next outgoing edge to try for the vertex on the stack
        vs.push(from);
        idx.push(0);
        visited.put(from, 1);
        DynArray<unsigned long long> cur;  // current DFS path
        cur.push(from);
        if (from == target) {
            path = cur;
            return true;
        }
        while (!vs.empty()) {
            unsigned long long u = vs.top();
            int& i = idx.top();
            Vertex* v = get(u);
            if (!v || i >= v->out.size()) {
                vs.pop();
                idx.pop();
                cur.pop();
                continue;
            }
            unsigned long long w = v->out[i].other;
            i++;
            if (w == target) {
                cur.push(w);
                path = cur;
                return true;
            }
            if (!visited.has(w)) {
                visited.put(w, 1);
                vs.push(w);
                idx.push(0);
                cur.push(w);
            }
        }
        return false;
    }

    // Finds any cycle (iterative DFS with colours). Fills cycle with the
    // vertices of the cycle, first vertex repeated at the end.
    bool findCycle(DynArray<unsigned long long>& cycle) const {
        IdSet color;  // 1 = on stack, 2 = done
        for (int s = 0; s < verts.size(); s++) {
            unsigned long long start = verts[s]->file;
            if (color.has(start)) continue;
            Stack<unsigned long long> vs;
            Stack<int> idx;
            DynArray<unsigned long long> cur;
            vs.push(start);
            idx.push(0);
            cur.push(start);
            color.put(start, 1);
            while (!vs.empty()) {
                unsigned long long u = vs.top();
                int& i = idx.top();
                Vertex* v = get(u);
                if (!v || i >= v->out.size()) {
                    color.put(u, 2);
                    vs.pop();
                    idx.pop();
                    cur.pop();
                    continue;
                }
                unsigned long long w = v->out[i].other;
                i++;
                int* c = color.find(w);
                if (c && *c == 1) {
                    cycle.clear();
                    int at = 0;
                    while (cur[at] != w) at++;
                    for (int j = at; j < cur.size(); j++) cycle.push(cur[j]);
                    cycle.push(w);
                    return true;
                }
                if (!c) {
                    color.put(w, 1);
                    vs.push(w);
                    idx.push(0);
                    cur.push(w);
                }
            }
        }
        return false;
    }

private:
    static void bumpList(DynArray<Edge>& a, unsigned long long other, int delta) {
        int i = findEdge(a, other);
        if (i < 0) {
            if (delta > 0) {
                Edge e = {other, delta};
                a.push(e);
            }
            return;
        }
        a[i].count += delta;
        if (a[i].count <= 0) a.removeAt(i);
    }
};
