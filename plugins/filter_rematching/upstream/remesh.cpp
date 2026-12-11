// SPDX-License-Identifier: MIT
//
// Native implementation of the ReMatching remeshing algorithm.
//
//   F. Maggioli, D. Baieri, E. Rodola, S. Melzi,
//   "ReMatching: Low-Resolution Representations for Scalable Shape Correspondence"
//   https://arxiv.org/abs/2305.09274
//
// This file mirrors addon/rematching_remesh/core_py.py operation by
// operation (same orderings, same tie rules, same floating point evaluation
// order), so that both implementations produce bit-identical results.
// Everything the reference code takes from Eigen, libigl and CUT is
// re-implemented here with the C++17 standard library only.

#include "remesh.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numeric>
#include <queue>
#include <set>
#include <stdexcept>
#include <unordered_map>
#include <utility>
#include <vector>

namespace rm {

namespace {

using i64 = int64_t;
constexpr double kInf = std::numeric_limits<double>::infinity();

// -----------------------------------------------------------------------------
//   Small helpers
// -----------------------------------------------------------------------------

inline double norm3(double x, double y, double z) { return std::sqrt((x * x + y * y) + z * z); }

struct Vec3 {
    double x, y, z;
};

inline Vec3 sub(const double *a, const double *b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }

inline Vec3 cross(const Vec3 &a, const Vec3 &b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

inline double norm(const Vec3 &v) { return norm3(v.x, v.y, v.z); }

inline i64 edge_key(i64 a, i64 b, i64 n) { return std::min(a, b) * n + std::max(a, b); }

double seqsum(const std::vector<double> &x) {
    double s = 0.0;
    bool first = true;
    for (double v : x) {
        if (first) { s = v; first = false; }
        else s += v;
    }
    return s;
}

// Union-find whose representative is the smallest node of the component.
struct MinUnionFind {
    std::vector<i64> parent;
    explicit MinUnionFind(i64 n) : parent(static_cast<size_t>(n)) { std::iota(parent.begin(), parent.end(), i64(0)); }
    i64 find(i64 x) {
        i64 r = x;
        while (parent[r] != r) r = parent[r];
        while (parent[x] != r) { i64 nx = parent[x]; parent[x] = r; x = nx; }
        return r;
    }
    void unite(i64 a, i64 b) {
        a = find(a);
        b = find(b);
        if (a == b) return;
        if (a < b) parent[b] = a; else parent[a] = b;
    }
    // labels in [0, #components) ordered by the smallest node
    std::vector<i64> labels(i64 &ncomp) {
        const i64 n = static_cast<i64>(parent.size());
        std::vector<i64> lab(static_cast<size_t>(n)), root_label(static_cast<size_t>(n), -1);
        ncomp = 0;
        for (i64 i = 0; i < n; ++i) {
            i64 r = find(i);
            if (root_label[r] < 0) root_label[r] = ncomp++;
            lab[i] = root_label[r];
        }
        return lab;
    }
};

// -----------------------------------------------------------------------------
//   Mesh with per-vertex recipes and per-face rows
// -----------------------------------------------------------------------------

struct Mesh {
    std::vector<double> V;   // 3n
    std::vector<i64> Ri;     // 3n
    std::vector<double> Rw;  // 3n
    std::vector<i64> F;      // 3m
    std::vector<i64> FA;     // w*m
    int w = 3;

    i64 nv() const { return static_cast<i64>(V.size() / 3); }
    i64 nf() const { return static_cast<i64>(F.size() / 3); }

    void take_vertices(const std::vector<i64> &idx) {
        std::vector<double> V2(idx.size() * 3), Rw2(idx.size() * 3);
        std::vector<i64> Ri2(idx.size() * 3);
        for (size_t i = 0; i < idx.size(); ++i)
            for (int c = 0; c < 3; ++c) {
                V2[3 * i + c] = V[3 * idx[i] + c];
                Ri2[3 * i + c] = Ri[3 * idx[i] + c];
                Rw2[3 * i + c] = Rw[3 * idx[i] + c];
            }
        V.swap(V2);
        Ri.swap(Ri2);
        Rw.swap(Rw2);
    }

    void keep_faces(const std::vector<char> &keep) {
        std::vector<i64> F2, FA2;
        F2.reserve(F.size());
        FA2.reserve(FA.size());
        for (i64 f = 0; f < nf(); ++f) {
            if (!keep[f]) continue;
            F2.insert(F2.end(), F.begin() + 3 * f, F.begin() + 3 * f + 3);
            FA2.insert(FA2.end(), FA.begin() + w * f, FA.begin() + w * f + w);
        }
        F.swap(F2);
        FA.swap(FA2);
    }

    void select_faces(const std::vector<i64> &idx) {
        std::vector<i64> F2, FA2;
        F2.reserve(idx.size() * 3);
        FA2.reserve(idx.size() * w);
        for (i64 f : idx) {
            F2.insert(F2.end(), F.begin() + 3 * f, F.begin() + 3 * f + 3);
            FA2.insert(FA2.end(), FA.begin() + w * f, FA.begin() + w * f + w);
        }
        F.swap(F2);
        FA.swap(FA2);
    }

    void remove_unreferenced() {
        std::vector<char> used(static_cast<size_t>(nv()), 0);
        for (i64 v : F) used[v] = 1;
        std::vector<i64> keep, remap(static_cast<size_t>(nv()), -1);
        for (i64 i = 0; i < nv(); ++i)
            if (used[i]) { remap[i] = static_cast<i64>(keep.size()); keep.push_back(i); }
        take_vertices(keep);
        for (i64 &v : F) v = remap[v];
    }
};

std::vector<double> double_area(const Mesh &M) {
    std::vector<double> a(static_cast<size_t>(M.nf()));
    for (i64 f = 0; f < M.nf(); ++f) {
        const double *p0 = &M.V[3 * M.F[3 * f]];
        const double *p1 = &M.V[3 * M.F[3 * f + 1]];
        const double *p2 = &M.V[3 * M.F[3 * f + 2]];
        a[f] = norm(cross(sub(p1, p0), sub(p2, p0)));
    }
    return a;
}

// keys of face edges j = (F[j], F[j+1]), face-major
std::vector<i64> face_edge_keys(const Mesh &M) {
    const i64 n = M.nv();
    std::vector<i64> k(static_cast<size_t>(3 * M.nf()));
    for (i64 f = 0; f < M.nf(); ++f)
        for (int j = 0; j < 3; ++j)
            k[3 * f + j] = edge_key(M.F[3 * f + j], M.F[3 * f + (j + 1) % 3], n);
    return k;
}

std::vector<i64> stable_argsort(const std::vector<i64> &keys) {
    std::vector<i64> order(keys.size());
    std::iota(order.begin(), order.end(), i64(0));
    std::stable_sort(order.begin(), order.end(), [&](i64 a, i64 b) { return keys[a] < keys[b]; });
    return order;
}

// 0.5 * (R[a] + R[b]) merged by input vertex (at most three distinct ones)
void merge_recipe(const Mesh &M, i64 a, i64 b, i64 *oi, double *ow) {
    i64 idx[6];
    double w[6];
    for (int c = 0; c < 3; ++c) {
        idx[c] = M.Ri[3 * a + c];
        w[c] = M.Rw[3 * a + c] * 0.5;
        idx[3 + c] = M.Ri[3 * b + c];
        w[3 + c] = M.Rw[3 * b + c] * 0.5;
    }
    int order[6] = {0, 1, 2, 3, 4, 5};
    std::stable_sort(order, order + 6, [&](int x, int y) { return idx[x] < idx[y]; });
    i64 ui[6];
    double uw[6];
    int nu = 0;
    for (int c = 0; c < 6; ++c) {
        int o = order[c];
        if (nu > 0 && ui[nu - 1] == idx[o]) uw[nu - 1] += w[o];
        else { ui[nu] = idx[o]; uw[nu] = w[o]; ++nu; }
    }
    i64 si[3];
    double sw[3];
    int ns = 0;
    for (int c = 0; c < nu && ns < 3; ++c)
        if (uw[c] != 0.0) { si[ns] = ui[c]; sw[ns] = uw[c]; ++ns; }
    if (ns == 0) { si[0] = ui[0]; sw[0] = 0.0; ns = 1; }
    for (int c = 0; c < 3; ++c) {
        if (c < ns) { oi[c] = si[c]; ow[c] = sw[c]; }
        else { oi[c] = si[0]; ow[c] = 0.0; }
    }
}

// -----------------------------------------------------------------------------
//   Manifold repair and clean-up (clean.cpp)
// -----------------------------------------------------------------------------

void repair_non_manifold_edges(Mesh &M) {
    if (M.nf() == 0) return;
    std::vector<i64> keys = face_edge_keys(M);
    std::unordered_map<i64, i64> count;
    count.reserve(keys.size());
    i64 maxc = 0;
    for (i64 k : keys) maxc = std::max(maxc, ++count[k]);
    if (maxc <= 2) return;
    std::vector<double> area = double_area(M);
    struct E { i64 key; double negarea; i64 face; };
    std::vector<E> bad;
    for (size_t i = 0; i < keys.size(); ++i)
        if (count[keys[i]] > 2) bad.push_back({keys[i], -area[i / 3], static_cast<i64>(i / 3)});
    std::stable_sort(bad.begin(), bad.end(), [](const E &a, const E &b) {
        if (a.key != b.key) return a.key < b.key;
        return a.negarea < b.negarea;
    });
    std::vector<char> keep(static_cast<size_t>(M.nf()), 1);
    size_t start = 0;
    for (size_t i = 0; i < bad.size(); ++i) {
        if (i > 0 && bad[i].key != bad[i - 1].key) start = i;
        if (i - start >= 2) keep[bad[i].face] = 0;
    }
    M.keep_faces(keep);
}

void repair_non_manifold_vertices(Mesh &M) {
    const i64 nF = M.nf(), nV = M.nv();
    if (nF == 0) return;
    const std::vector<i64> &corner_v = M.F;
    std::vector<i64> keys(static_cast<size_t>(3 * nF)), ca(static_cast<size_t>(3 * nF)), cb(static_cast<size_t>(3 * nF));
    for (i64 f = 0; f < nF; ++f)
        for (int j = 0; j < 3; ++j) {
            const int j1 = (j + 1) % 3;
            keys[3 * f + j] = edge_key(M.F[3 * f + j], M.F[3 * f + j1], nV);
            ca[3 * f + j] = 3 * f + j;
            cb[3 * f + j] = 3 * f + j1;
        }
    std::vector<i64> order = stable_argsort(keys);
    MinUnionFind uf(3 * nF);
    for (size_t s = 0; s + 1 < order.size(); ++s) {
        if (keys[order[s]] != keys[order[s + 1]]) continue;
        const i64 h1 = order[s], h2 = order[s + 1];
        const i64 c1s[4] = {ca[h1], cb[h1], ca[h1], cb[h1]};
        const i64 c2s[4] = {ca[h2], cb[h2], cb[h2], ca[h2]};
        for (int q = 0; q < 4; ++q)
            if (corner_v[c1s[q]] == corner_v[c2s[q]]) uf.unite(c1s[q], c2s[q]);
    }
    i64 ncomp = 0;
    std::vector<i64> lab = uf.labels(ncomp);
    // fans = distinct (vertex, label) pairs, sorted
    std::vector<i64> corners(static_cast<size_t>(3 * nF));
    std::iota(corners.begin(), corners.end(), i64(0));
    std::stable_sort(corners.begin(), corners.end(), [&](i64 a, i64 b) {
        if (corner_v[a] != corner_v[b]) return corner_v[a] < corner_v[b];
        return lab[a] < lab[b];
    });
    std::vector<i64> fan_of_corner(static_cast<size_t>(3 * nF));
    std::vector<i64> fan_vertex;
    for (size_t s = 0; s < corners.size(); ++s) {
        const i64 c = corners[s];
        if (s == 0 || corner_v[c] != corner_v[corners[s - 1]] || lab[c] != lab[corners[s - 1]])
            fan_vertex.push_back(corner_v[c]);
        fan_of_corner[c] = static_cast<i64>(fan_vertex.size()) - 1;
    }
    std::vector<i64> new_index(fan_vertex.size());
    std::vector<i64> extra_src;
    for (size_t u = 0; u < fan_vertex.size(); ++u) {
        if (u == 0 || fan_vertex[u] != fan_vertex[u - 1]) new_index[u] = fan_vertex[u];
        else { new_index[u] = nV + static_cast<i64>(extra_src.size()); extra_src.push_back(fan_vertex[u]); }
    }
    if (extra_src.empty()) return;
    std::vector<i64> take(static_cast<size_t>(nV));
    std::iota(take.begin(), take.end(), i64(0));
    take.insert(take.end(), extra_src.begin(), extra_src.end());
    M.take_vertices(take);
    for (i64 c = 0; c < 3 * nF; ++c) M.F[c] = new_index[fan_of_corner[c]];
}

void make_manifold(Mesh &M) {
    repair_non_manifold_edges(M);
    repair_non_manifold_vertices(M);
}

void remove_small_components(Mesh &M, double area_fraction) {
    if (M.nf() == 0) return;
    std::vector<double> dbl = double_area(M);
    const double tot = seqsum(dbl);
    std::vector<i64> keys = face_edge_keys(M);
    std::vector<i64> order = stable_argsort(keys);
    MinUnionFind uf(M.nf());
    for (size_t s = 0; s + 1 < order.size(); ++s)
        if (keys[order[s]] == keys[order[s + 1]]) uf.unite(order[s] / 3, order[s + 1] / 3);
    i64 nc = 0;
    std::vector<i64> lab = uf.labels(nc);
    std::vector<double> c_area(static_cast<size_t>(nc), 0.0);
    std::vector<i64> c_count(static_cast<size_t>(nc), 0);
    for (i64 f = 0; f < M.nf(); ++f) { c_area[lab[f]] += dbl[f]; c_count[lab[f]] += 1; }
    std::vector<char> c_delete(static_cast<size_t>(nc));
    bool all = true;
    for (i64 c = 0; c < nc; ++c) {
        c_delete[c] = (c_area[c] <= area_fraction * tot) || (c_count[c] <= 3);
        all = all && c_delete[c];
    }
    if (all && nc > 0) {
        i64 best = 0;
        for (i64 c = 1; c < nc; ++c) if (c_area[c] > c_area[best]) best = c;
        c_delete[best] = 0;
    }
    std::vector<char> keep(static_cast<size_t>(M.nf()));
    for (i64 f = 0; f < M.nf(); ++f) keep[f] = !c_delete[lab[f]];
    M.keep_faces(keep);
    M.remove_unreferenced();
}

void remove_degeneracies(Mesh &M, double dist_threshold) {
    M.remove_unreferenced();
    const i64 n = M.nv();
    if (n == 0) return;
    std::vector<i64> q(static_cast<size_t>(3 * n));
    for (i64 i = 0; i < 3 * n; ++i) q[i] = static_cast<i64>(std::nearbyint(M.V[i] / dist_threshold));
    std::vector<i64> order(static_cast<size_t>(n));
    std::iota(order.begin(), order.end(), i64(0));
    auto less = [&](i64 a, i64 b) {
        for (int c = 0; c < 3; ++c)
            if (q[3 * a + c] != q[3 * b + c]) return q[3 * a + c] < q[3 * b + c];
        return false;
    };
    std::stable_sort(order.begin(), order.end(), less);
    std::vector<i64> first, inv(static_cast<size_t>(n));
    for (size_t s = 0; s < order.size(); ++s) {
        if (s == 0 || less(order[s - 1], order[s])) first.push_back(order[s]);
        inv[order[s]] = static_cast<i64>(first.size()) - 1;
    }
    M.take_vertices(first);
    for (i64 &v : M.F) v = inv[v];
    std::vector<char> keep(static_cast<size_t>(M.nf()));
    for (i64 f = 0; f < M.nf(); ++f) {
        const i64 *t = &M.F[3 * f];
        keep[f] = t[0] != t[1] && t[1] != t[2] && t[2] != t[0];
    }
    M.keep_faces(keep);
}

void clean_up(Mesh &M, double area_fraction, double dist_threshold) {
    remove_degeneracies(M, dist_threshold);
    make_manifold(M);
    if (area_fraction > 0.0) remove_small_components(M, area_fraction);
    else M.remove_unreferenced();
}

// -----------------------------------------------------------------------------
//   Resampling (preprocess.cpp)
// -----------------------------------------------------------------------------

double max_edge_length(const Mesh &M, i64 output_size) {
    const double avg_area = seqsum(double_area(M)) / (4.0 * static_cast<double>(output_size));
    return 2.0 * std::sqrt(avg_area / std::sqrt(3.0));
}

void resample_mesh(Mesh &M, double max_edge_len, int max_passes = 64) {
    for (int pass = 0; pass < max_passes; ++pass) {
        const i64 nV = M.nv(), nF = M.nf();
        if (nF == 0) break;
        // opposite edge of vertex j: (F[j+1], F[j+2])
        std::vector<i64> keys(static_cast<size_t>(3 * nF));
        for (i64 f = 0; f < nF; ++f)
            for (int j = 0; j < 3; ++j)
                keys[3 * f + j] = edge_key(M.F[3 * f + (j + 1) % 3], M.F[3 * f + (j + 2) % 3], nV);
        std::vector<i64> ukeys(keys);
        std::sort(ukeys.begin(), ukeys.end());
        ukeys.erase(std::unique(ukeys.begin(), ukeys.end()), ukeys.end());
        std::vector<i64> mid_index(ukeys.size(), -1);
        std::vector<i64> sa, sb;
        for (size_t u = 0; u < ukeys.size(); ++u) {
            const i64 a = ukeys[u] / nV, b = ukeys[u] % nV;
            const double *pa = &M.V[3 * a], *pb = &M.V[3 * b];
            if (norm3(pa[0] - pb[0], pa[1] - pb[1], pa[2] - pb[2]) > max_edge_len) {
                mid_index[u] = nV + static_cast<i64>(sa.size());
                sa.push_back(a);
                sb.push_back(b);
            }
        }
        if (sa.empty()) break;
        const size_t nn = sa.size();
        std::vector<i64> nRi(nn * 3);
        std::vector<double> nRw(nn * 3), nVv(nn * 3);
        for (size_t i = 0; i < nn; ++i) {
            merge_recipe(M, sa[i], sb[i], &nRi[3 * i], &nRw[3 * i]);
            for (int c = 0; c < 3; ++c) nVv[3 * i + c] = 0.5 * (M.V[3 * sa[i] + c] + M.V[3 * sb[i] + c]);
        }
        M.V.insert(M.V.end(), nVv.begin(), nVv.end());
        M.Ri.insert(M.Ri.end(), nRi.begin(), nRi.end());
        M.Rw.insert(M.Rw.end(), nRw.begin(), nRw.end());

        std::vector<i64> NV(static_cast<size_t>(3 * nF));
        std::vector<int> ns(static_cast<size_t>(nF), 0);
        for (i64 f = 0; f < nF; ++f)
            for (int j = 0; j < 3; ++j) {
                const size_t u = static_cast<size_t>(std::lower_bound(ukeys.begin(), ukeys.end(), keys[3 * f + j]) - ukeys.begin());
                NV[3 * f + j] = mid_index[u];
                if (mid_index[u] >= 0) ns[f]++;
            }
        const int w = M.w;
        std::vector<i64> newF, newA;
        newF.reserve(static_cast<size_t>(12 * nF));
        auto push = [&](i64 a, i64 b, i64 c, i64 f) {
            newF.push_back(a); newF.push_back(b); newF.push_back(c);
            newA.insert(newA.end(), M.FA.begin() + w * f, M.FA.begin() + w * f + w);
        };
        auto fv = [&](i64 f, int j) { return M.F[3 * f + j]; };
        auto nvv = [&](i64 f, int j) { return NV[3 * f + j]; };
        for (i64 f = 0; f < nF; ++f) if (ns[f] == 0) push(fv(f, 0), fv(f, 1), fv(f, 2), f);
        // three splits, block by block
        for (int blk = 0; blk < 4; ++blk)
            for (i64 f = 0; f < nF; ++f) {
                if (ns[f] != 3) continue;
                if (blk == 0) push(nvv(f, 0), nvv(f, 1), nvv(f, 2), f);
                else if (blk == 1) push(nvv(f, 2), nvv(f, 1), fv(f, 0), f);
                else if (blk == 2) push(nvv(f, 0), nvv(f, 2), fv(f, 1), f);
                else push(nvv(f, 1), nvv(f, 0), fv(f, 2), f);
            }
        // one split
        for (int blk = 0; blk < 2; ++blk)
            for (i64 f = 0; f < nF; ++f) {
                if (ns[f] != 1) continue;
                int j = 0;
                while (nvv(f, j) < 0) ++j;
                const i64 fj = fv(f, j), fj1 = fv(f, (j + 1) % 3), fj2 = fv(f, (j + 2) % 3), nj = nvv(f, j);
                if (blk == 0) push(fj, fj1, nj, f);
                else push(fj2, fj, nj, f);
            }
        // two splits
        for (int blk = 0; blk < 3; ++blk)
            for (i64 f = 0; f < nF; ++f) {
                if (ns[f] != 2) continue;
                int j2 = 0;
                while (nvv(f, j2) >= 0) ++j2;
                const int j0 = (j2 + 1) % 3, j1 = (j2 + 2) % 3;
                const i64 f0 = fv(f, j0), f1 = fv(f, j1), f2 = fv(f, j2), n0 = nvv(f, j0), n1 = nvv(f, j1);
                if (blk == 0) { push(n1, n0, f2, f); continue; }
                const double *p;
                const double *q;
                p = &M.V[3 * f0]; q = &M.V[3 * n0];
                const double e0 = norm3(p[0] - q[0], p[1] - q[1], p[2] - q[2]);
                p = &M.V[3 * f1]; q = &M.V[3 * n1];
                const double e1 = norm3(p[0] - q[0], p[1] - q[1], p[2] - q[2]);
                const bool c = e1 < e0;
                if (blk == 1) push(f0, f1, c ? n1 : n0, f);
                else push(c ? f1 : f0, n0, n1, f);
            }
        M.F.swap(newF);
        M.FA.swap(newA);
    }
}

// -----------------------------------------------------------------------------
//   Edge weights (graph.cpp, plus the isophotic extension)
// -----------------------------------------------------------------------------

std::vector<double> vertex_normals(const Mesh &M) {
    const i64 nV = M.nv(), nF = M.nf();
    std::vector<Vec3> fn(static_cast<size_t>(nF));
    for (i64 f = 0; f < nF; ++f) {
        const double *p0 = &M.V[3 * M.F[3 * f]];
        fn[f] = cross(sub(&M.V[3 * M.F[3 * f + 1]], p0), sub(&M.V[3 * M.F[3 * f + 2]], p0));
    }
    std::vector<double> N(static_cast<size_t>(3 * nV), 0.0);
    for (int j = 0; j < 3; ++j)
        for (i64 f = 0; f < nF; ++f) {
            const i64 v = M.F[3 * f + j];
            N[3 * v] += fn[f].x;
            N[3 * v + 1] += fn[f].y;
            N[3 * v + 2] += fn[f].z;
        }
    std::vector<double> ln(static_cast<size_t>(nV));
    bool anybad = false;
    for (i64 v = 0; v < nV; ++v) {
        ln[v] = norm3(N[3 * v], N[3 * v + 1], N[3 * v + 2]);
        if (!(ln[v] > 0.0)) anybad = true;
    }
    if (anybad) {
        std::vector<double> fa(static_cast<size_t>(nF));
        for (i64 f = 0; f < nF; ++f) fa[f] = norm(fn[f]);
        std::vector<i64> best(static_cast<size_t>(nV), -1);
        for (i64 f = 0; f < nF; ++f)        // corner order: face-major
            for (int j = 0; j < 3; ++j) {
                const i64 v = M.F[3 * f + j];
                if (best[v] < 0 || fa[f] > fa[best[v]]) best[v] = f;
            }
        for (i64 v = 0; v < nV; ++v) {
            if (ln[v] > 0.0) continue;
            const i64 f = best[v];
            if (f >= 0 && fa[f] > 0.0) { N[3 * v] = fn[f].x; N[3 * v + 1] = fn[f].y; N[3 * v + 2] = fn[f].z; }
            else { N[3 * v] = 0.0; N[3 * v + 1] = 0.0; N[3 * v + 2] = 1.0; }
        }
        for (i64 v = 0; v < nV; ++v) ln[v] = norm3(N[3 * v], N[3 * v + 1], N[3 * v + 2]);
    }
    for (i64 v = 0; v < nV; ++v)
        for (int c = 0; c < 3; ++c) N[3 * v + c] = N[3 * v + c] / ln[v];
    for (i64 v = 0; v < nV; ++v) {
        const double l2 = norm3(N[3 * v], N[3 * v + 1], N[3 * v + 2]);
        for (int c = 0; c < 3; ++c) N[3 * v + c] = N[3 * v + c] / l2;
    }
    return N;
}

struct Adjacency {
    std::vector<i64> start;   // n + 1
    std::vector<i64> nb;
    std::vector<double> w;
};

Adjacency build_adjacency(const Mesh &M, double isophotic_weight) {
    const i64 n = M.nv(), nF = M.nf();
    std::vector<i64> keys;
    keys.reserve(static_cast<size_t>(6 * nF));
    for (i64 f = 0; f < nF; ++f) {
        const i64 a = M.F[3 * f], b = M.F[3 * f + 1], c = M.F[3 * f + 2];
        keys.push_back(a * n + b); keys.push_back(b * n + c); keys.push_back(c * n + a);
        keys.push_back(b * n + a); keys.push_back(c * n + b); keys.push_back(a * n + c);
    }
    std::sort(keys.begin(), keys.end());
    keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
    const size_t E = keys.size();
    Adjacency A;
    A.nb.resize(E);
    A.w.resize(E);
    A.start.assign(static_cast<size_t>(n + 1), 0);
    std::vector<i64> ea(E);
    for (size_t e = 0; e < E; ++e) {
        ea[e] = keys[e] / n;
        A.nb[e] = keys[e] % n;
        const double *p = &M.V[3 * ea[e]], *q = &M.V[3 * A.nb[e]];
        A.w[e] = norm3(p[0] - q[0], p[1] - q[1], p[2] - q[2]);
        A.start[ea[e] + 1]++;
    }
    for (i64 i = 0; i < n; ++i) A.start[i + 1] += A.start[i];
    const double t = std::min(std::max(isophotic_weight, 0.0), 1.0);
    if (t > 0.0 && E > 0) {
        const double mean_len = seqsum(A.w) / static_cast<double>(E);
        const std::vector<double> N = vertex_normals(M);
        for (size_t e = 0; e < E; ++e) {
            const double w_rel = mean_len > 0.0 ? A.w[e] / mean_len : A.w[e];
            const double *na = &N[3 * ea[e]], *nb = &N[3 * A.nb[e]];
            const Vec3 cr = cross(Vec3{na[0], na[1], na[2]}, Vec3{nb[0], nb[1], nb[2]});
            const double s = norm(cr);
            const double c = (na[0] * nb[0] + na[1] * nb[1]) + na[2] * nb[2];
            const double iso = std::atan2(s, c);
            if (t >= 1.0) A.w[e] = iso + 1e-6 * w_rel;
            else A.w[e] = (1.0 - t) * w_rel + t * iso;
        }
    }
    return A;
}

// -----------------------------------------------------------------------------
//   Voronoi farthest point sampling (voronoifps.cpp, cut::MinHeap)
// -----------------------------------------------------------------------------

struct MT19937 {
    uint32_t mt[624];
    int index;
    explicit MT19937(uint32_t seed) {
        mt[0] = seed;
        for (int i = 1; i < 624; ++i) mt[i] = 1812433253u * (mt[i - 1] ^ (mt[i - 1] >> 30)) + static_cast<uint32_t>(i);
        index = 624;
    }
    uint32_t operator()() {
        if (index >= 624) {
            for (int i = 0; i < 624; ++i) {
                const uint32_t y = (mt[i] & 0x80000000u) | (mt[(i + 1) % 624] & 0x7FFFFFFFu);
                mt[i] = mt[(i + 397) % 624] ^ (y >> 1) ^ ((y & 1u) ? 0x9908B0DFu : 0u);
            }
            index = 0;
        }
        uint32_t y = mt[index++];
        y ^= y >> 11;
        y ^= (y << 7) & 0x9D2C5680u;
        y ^= (y << 15) & 0xEFC60000u;
        y ^= y >> 18;
        return y;
    }
};

// std::uniform_int_distribution<int>(0, n - 1) as implemented by libstdc++
i64 uniform_index(uint32_t seed, i64 n) {
    MT19937 eng(seed);
    const uint64_t un = static_cast<uint64_t>(n);
    uint64_t product = static_cast<uint64_t>(eng()) * un;
    uint64_t low = product & 0xFFFFFFFFull;
    if (low < un) {
        const uint64_t threshold = (0x100000000ull - un) % un;
        while (low < threshold) {
            product = static_cast<uint64_t>(eng()) * un;
            low = product & 0xFFFFFFFFull;
        }
    }
    return static_cast<i64>(product >> 32);
}

// cut::MinHeap used as a max-heap (keys stored negated), same sift rules
struct MaxHeap {
    std::vector<double> keys;
    std::vector<i64> ids, perm;
    explicit MaxHeap(const std::vector<double> &k) {
        keys.reserve(k.size()); ids.reserve(k.size()); perm.reserve(k.size());
        for (double x : k) {
            perm.push_back(static_cast<i64>(keys.size()));
            ids.push_back(static_cast<i64>(keys.size()));
            keys.push_back(-x);
            move_up(static_cast<i64>(keys.size()) - 1);
        }
    }
    void move_up(i64 element) {
        i64 v = perm[element];
        const double kv = keys[v];
        const i64 iv = ids[v];
        while (v != 0) {
            const i64 p = (v - 1) >> 1;
            if (keys[p] < kv) break;
            keys[v] = keys[p]; ids[v] = ids[p]; perm[ids[v]] = v;
            v = p;
        }
        keys[v] = kv; ids[v] = iv; perm[iv] = v;
    }
    void move_down(i64 element) {
        const i64 size = static_cast<i64>(keys.size());
        i64 v = perm[element];
        const double kv = keys[v];
        const i64 iv = ids[v];
        while (true) {
            i64 u = (v << 1) + 1;
            if (u >= size) break;
            if (u < size - 1 && keys[u] > keys[u + 1]) ++u;
            if (keys[u] > kv) break;
            keys[v] = keys[u]; ids[v] = ids[u]; perm[ids[v]] = v;
            v = u;
        }
        keys[v] = kv; ids[v] = iv; perm[iv] = v;
    }
    double get_key(i64 element) const { return -keys[perm[element]]; }
    void set_key(i64 element, double new_key) {
        new_key = -new_key;
        const i64 v = perm[element];
        const double old = keys[v];
        if (new_key > old) { keys[v] = new_key; move_down(element); }
        else if (new_key < old) { keys[v] = new_key; move_up(element); }
    }
};

using QItem = std::pair<double, i64>;
using MinQueue = std::priority_queue<QItem, std::vector<QItem>, std::greater<QItem>>;

struct VoronoiFPS {
    const Adjacency &A;
    i64 n;
    std::vector<i64> samples;
    std::vector<char> is_sample;
    std::vector<i64> part;
    std::vector<double> dist;
    MaxHeap *heap = nullptr;

    VoronoiFPS(const Adjacency &adj, i64 nv, uint32_t seed) : A(adj), n(nv) {
        const i64 first = uniform_index(seed, n);
        samples.push_back(first);
        is_sample.assign(static_cast<size_t>(n), 0);
        is_sample[first] = 1;
        part.assign(static_cast<size_t>(n), 0);
        dist.assign(static_cast<size_t>(n), kInf);
        dist[first] = 0.0;
        MinQueue Q;
        Q.emplace(0.0, first);
        while (!Q.empty()) {
            const QItem it = Q.top();
            Q.pop();
            const double W = it.first;
            const i64 cur = it.second;
            if (W > dist[cur]) continue;
            for (i64 e = A.start[cur]; e < A.start[cur + 1]; ++e) {
                const i64 nb = A.nb[e];
                const double nd = W + A.w[e];
                if (dist[nb] <= nd) continue;
                dist[nb] = nd;
                Q.emplace(nd, nb);
            }
        }
        heap = new MaxHeap(dist);
    }
    ~VoronoiFPS() { delete heap; }
    VoronoiFPS(const VoronoiFPS &) = delete;
    VoronoiFPS &operator=(const VoronoiFPS &) = delete;

    i64 num_samples() const { return static_cast<i64>(samples.size()); }
    std::pair<i64, double> farthest() const { return {heap->ids[0], -heap->keys[0]}; }

    bool add_sample(i64 s) {
        if (is_sample[s]) return false;
        const i64 k = num_samples();
        dist[s] = 0.0;
        part[s] = k;
        MinQueue Q;
        Q.emplace(0.0, s);
        while (!Q.empty()) {
            const QItem it = Q.top();
            Q.pop();
            const double W = it.first;
            const i64 cur = it.second;
            if (W > dist[cur]) continue;
            if (W < heap->get_key(cur)) heap->set_key(cur, W);
            for (i64 e = A.start[cur]; e < A.start[cur + 1]; ++e) {
                const i64 nb = A.nb[e];
                const double nd = W + A.w[e];
                if (dist[nb] <= nd) continue;
                dist[nb] = nd;
                Q.emplace(nd, nb);
                part[nb] = k;
            }
        }
        samples.push_back(s);
        is_sample[s] = 1;
        return true;
    }
};

// -----------------------------------------------------------------------------
//   Flat union refinement (flatunion.cpp, regiondict.cpp)
// -----------------------------------------------------------------------------

inline void sort3(i64 &a, i64 &b, i64 &c) {
    if (a > b) std::swap(a, b);
    if (b > c) std::swap(b, c);
    if (a > b) std::swap(a, b);
}

std::vector<i64> flat_union_step(const VoronoiFPS &fps, const Mesh &M,
                                 const std::vector<i64> &E_int, const std::vector<i64> &V_int) {
    const i64 K = fps.num_samples();
    const std::vector<i64> &P = fps.part;
    const std::vector<double> &D = fps.dist;
    const i64 nF = M.nf();

    // farthest vertex of each cell: first maximum met visiting the faces
    std::vector<i64> far_v(static_cast<size_t>(K), -1);
    std::vector<double> far_d(static_cast<size_t>(K), -kInf);
    for (i64 c = 0; c < 3 * nF; ++c) {
        const i64 v = M.F[c];
        const i64 p = P[v];
        if (far_v[p] < 0 || D[v] > far_d[p]) { far_v[p] = v; far_d[p] = D[v]; }
    }
    std::vector<i64> farthest(fps.samples);
    for (i64 p = 0; p < K; ++p)
        if (far_v[p] >= 0 && far_d[p] > 0.0) farthest[p] = far_v[p];

    // adjacent cells and the break point of their boundary
    std::unordered_map<i64, std::pair<i64, double>> bound;   // pair key -> (vertex, D)
    std::vector<i64> region2_keys;
    for (i64 f = 0; f < nF; ++f)
        for (int j = 0; j < 3; ++j) {
            const i64 ea = M.F[3 * f + j], eb = M.F[3 * f + (j + 1) % 3];
            const i64 pa = P[ea], pb = P[eb];
            if (pa == pb) continue;
            const i64 key = std::min(pa, pb) * K + std::max(pa, pb);
            const i64 bv = D[eb] > D[ea] ? eb : ea;
            auto it = bound.find(key);
            if (it == bound.end()) { bound.emplace(key, std::make_pair(bv, D[bv])); region2_keys.push_back(key); }
            else if (D[bv] > it->second.second) it->second = std::make_pair(bv, D[bv]);
        }

    // Euler characteristic by inclusion-exclusion
    std::vector<i64> c1(static_cast<size_t>(K), 0);
    std::unordered_map<i64, i64> c2, c3;
    std::unordered_map<i64, std::vector<i64>> mids;
    std::vector<i64> region3_keys;
    for (i64 v : V_int) c1[P[v]] += 1;
    for (size_t e = 0; e < E_int.size() / 2; ++e) {
        const i64 qa = P[E_int[2 * e]], qb = P[E_int[2 * e + 1]];
        c1[qa] -= 1;
        if (qa != qb) {
            c1[qb] -= 1;
            c2[std::min(qa, qb) * K + std::max(qa, qb)] -= 1;
        }
    }
    for (i64 f = 0; f < nF; ++f) {
        i64 s0 = P[M.F[3 * f]], s1 = P[M.F[3 * f + 1]], s2 = P[M.F[3 * f + 2]];
        sort3(s0, s1, s2);
        const bool d01 = s1 != s0, d12 = s2 != s1;
        c1[s0] += 1;
        if (d01) c1[s1] += 1;
        if (d12) c1[s2] += 1;
        if (d01 && d12) {
            c2[s0 * K + s1] += 1;
            c2[s0 * K + s2] += 1;
            c2[s1 * K + s2] += 1;
            const i64 tk = (s0 * K + s1) * K + s2;
            if (c3[tk]++ == 0) region3_keys.push_back(tk);
            // midpoint candidate: farthest non-sample corner (stable on ties)
            int ord[3] = {0, 1, 2};
            std::stable_sort(ord, ord + 3, [&](int x, int y) { return D[M.F[3 * f + x]] > D[M.F[3 * f + y]]; });
            for (int q = 0; q < 3; ++q) {
                const i64 v = M.F[3 * f + ord[q]];
                if (!fps.is_sample[v]) { mids[tk].push_back(v); break; }
            }
        } else if (d01 != d12) {
            c2[s0 * K + s2] += 1;
        }
    }
    auto get = [](const std::unordered_map<i64, i64> &m, i64 k) {
        auto it = m.find(k);
        return it == m.end() ? i64(0) : it->second;
    };

    std::set<i64> news;
    for (i64 p = 0; p < K; ++p)
        if (c1[p] != 1) news.insert(farthest[p]);
    for (i64 key : region2_keys) {
        const i64 a = key / K, b = key % K;
        if (c1[a] + c1[b] - get(c2, key) != 1) news.insert(bound[key].first);
    }
    for (i64 tk : region3_keys) {
        const i64 r0 = tk / (K * K), r1 = (tk / K) % K, r2 = tk % K;
        const i64 chi = c1[r0] + c1[r1] + c1[r2] - get(c2, r0 * K + r1) - get(c2, r0 * K + r2)
                        - get(c2, r1 * K + r2) + get(c3, tk);
        if (chi != 1) {
            auto it = mids.find(tk);
            if (it != mids.end()) news.insert(it->second.begin(), it->second.end());
        }
    }
    std::vector<i64> out;
    for (i64 v : news)
        if (!fps.is_sample[v]) out.push_back(v);
    return out;
}

// -----------------------------------------------------------------------------
//   Reconstruction (reconstruction.cpp)
// -----------------------------------------------------------------------------

Mesh mesh_from_voronoi(const Mesh &M, const VoronoiFPS &fps) {
    Mesh out;
    out.w = M.w;
    for (i64 v : fps.samples)
        for (int c = 0; c < 3; ++c) {
            out.V.push_back(M.V[3 * v + c]);
            out.Ri.push_back(M.Ri[3 * v + c]);
            out.Rw.push_back(M.Rw[3 * v + c]);
        }
    const std::vector<i64> &P = fps.part;
    const int w = M.w;
    std::vector<i64> T, TA;
    for (i64 f = 0; f < M.nf(); ++f) {
        i64 t[3] = {P[M.F[3 * f]], P[M.F[3 * f + 1]], P[M.F[3 * f + 2]]};
        if (t[0] == t[1] || t[1] == t[2] || t[2] == t[0]) continue;
        int r = 0;
        if (t[1] < t[r]) r = 1;
        if (t[2] < t[r]) r = 2;
        for (int c = 0; c < 3; ++c) T.push_back(t[(r + c) % 3]);
        const i64 *row = &M.FA[w * f];
        for (int c = 0; c < w; ++c) TA.push_back(w == 3 ? row[(r + c) % 3] : row[c]);
    }
    const i64 nT = static_cast<i64>(T.size() / 3);
    if (nT == 0) return out;
    const i64 K = fps.num_samples();
    std::vector<i64> okeys(static_cast<size_t>(nT)), ukeys(static_cast<size_t>(nT));
    for (i64 i = 0; i < nT; ++i) {
        okeys[i] = (T[3 * i] * K + T[3 * i + 1]) * K + T[3 * i + 2];
        i64 a = T[3 * i], b = T[3 * i + 1], c = T[3 * i + 2];
        sort3(a, b, c);
        ukeys[i] = (a * K + b) * K + c;
    }
    // distinct oriented triangles (sorted), first occurrence and count
    std::vector<i64> order = stable_argsort(okeys);
    struct O { i64 first, count, ukey; };
    std::vector<O> os;
    for (size_t s = 0; s < order.size(); ++s) {
        const i64 i = order[s];
        if (s == 0 || okeys[i] != okeys[order[s - 1]]) os.push_back({i, 1, ukeys[i]});
        else os.back().count++;
    }
    // per unordered triangle keep the most frequent orientation
    std::vector<size_t> oo(os.size());
    std::iota(oo.begin(), oo.end(), size_t(0));
    std::stable_sort(oo.begin(), oo.end(), [&](size_t a, size_t b) {
        if (os[a].ukey != os[b].ukey) return os[a].ukey < os[b].ukey;
        return os[a].count > os[b].count;
    });
    std::vector<i64> chosen;
    for (size_t s = 0; s < oo.size(); ++s)
        if (s == 0 || os[oo[s]].ukey != os[oo[s - 1]].ukey) chosen.push_back(os[oo[s]].first);
    std::sort(chosen.begin(), chosen.end());
    for (i64 i : chosen) {
        out.F.insert(out.F.end(), T.begin() + 3 * i, T.begin() + 3 * i + 3);
        out.FA.insert(out.FA.end(), TA.begin() + w * i, TA.begin() + w * i + w);
    }
    return out;
}

}  // namespace

// -----------------------------------------------------------------------------
//   Public entry point
// -----------------------------------------------------------------------------

Result remesh(const double *vertices, int64_t n_vertices, const int64_t *faces, int64_t n_faces,
              const int64_t *corner_rows, int row_width, const Params &prm) {
    if (n_vertices < 0 || n_faces < 0) throw std::invalid_argument("negative sizes");
    if (row_width < 0 || (corner_rows == nullptr && row_width != 0 && row_width != 3))
        throw std::invalid_argument("invalid row width");
    const int w = corner_rows ? row_width : 3;
    if (w <= 0) throw std::invalid_argument("invalid row width");
    for (int64_t i = 0; i < 3 * n_faces; ++i)
        if (faces[i] < 0 || faces[i] >= n_vertices) throw std::out_of_range("face index out of range");

    auto report = [&](double x) {
        if (prm.progress) prm.progress(std::min(std::max(x, 0.0), 1.0), prm.user_data);
    };

    Mesh M;
    M.w = w;
    M.V.assign(vertices, vertices + 3 * n_vertices);
    M.Ri.resize(static_cast<size_t>(3 * n_vertices));
    M.Rw.assign(static_cast<size_t>(3 * n_vertices), 0.0);
    for (int64_t i = 0; i < n_vertices; ++i) {
        M.Ri[3 * i] = M.Ri[3 * i + 1] = M.Ri[3 * i + 2] = i;
        M.Rw[3 * i] = 1.0;
    }
    M.F.assign(faces, faces + 3 * n_faces);
    if (corner_rows) M.FA.assign(corner_rows, corner_rows + static_cast<int64_t>(w) * n_faces);
    else M.FA.assign(static_cast<size_t>(3 * n_faces), 0);

    {
        std::vector<char> good(static_cast<size_t>(M.nf()));
        for (i64 f = 0; f < M.nf(); ++f) {
            const i64 *t = &M.F[3 * f];
            good[f] = t[0] != t[1] && t[1] != t[2] && t[2] != t[0];
        }
        M.keep_faces(good);
    }
    M.remove_unreferenced();

    Result R;
    auto finish = [&](const Mesh &X, int64_t ns, int64_t it) {
        R.vertices = X.V;
        R.faces = X.F;
        R.corner_rows = X.FA;
        R.recipe_idx = X.Ri;
        R.recipe_w = X.Rw;
        R.row_width = X.w;
        R.num_samples = ns;
        R.iterations = it;
        return R;
    };
    if (M.nf() == 0 || M.nv() < 3) return finish(M, M.nv(), 0);

    double ext[3];
    for (int c = 0; c < 3; ++c) {
        double lo = M.V[c], hi = M.V[c];
        for (i64 v = 1; v < M.nv(); ++v) { lo = std::min(lo, M.V[3 * v + c]); hi = std::max(hi, M.V[3 * v + c]); }
        ext[c] = hi - lo;
    }
    const double diag = norm3(ext[0], ext[1], ext[2]);
    const double dist_threshold = 1e-4 * (diag > 0 ? diag : 1.0);

    make_manifold(M);
    report(0.02);
    const int64_t num_samples = std::max<int64_t>(3, prm.num_samples);
    if (prm.resample) resample_mesh(M, max_edge_length(M, num_samples));
    report(0.05);

    // edges and boundary
    const i64 nV = M.nv();
    std::vector<i64> ek = face_edge_keys(M);
    std::sort(ek.begin(), ek.end());
    std::vector<i64> E_int;
    std::vector<char> boundary_vertex(static_cast<size_t>(nV), 0);
    for (size_t s = 0; s < ek.size();) {
        size_t e = s;
        while (e < ek.size() && ek[e] == ek[s]) ++e;
        const i64 a = ek[s] / nV, b = ek[s] % nV;
        if (e - s == 1) { boundary_vertex[a] = 1; boundary_vertex[b] = 1; }
        else { E_int.push_back(a); E_int.push_back(b); }
        s = e;
    }
    std::vector<i64> V_int;
    for (i64 v = 0; v < nV; ++v) if (!boundary_vertex[v]) V_int.push_back(v);

    const Adjacency A = build_adjacency(M, prm.isophotic_weight);
    VoronoiFPS fps(A, nV, prm.seed);
    const int64_t target = std::min<int64_t>(num_samples, nV);
    const int64_t step = std::max<int64_t>(1, target / 50);
    while (fps.num_samples() < target) {
        const auto fd = fps.farthest();
        if (fd.first < 0 || fd.second <= 0.0) break;
        fps.add_sample(fd.first);
        if (fps.num_samples() % step == 0)
            report(0.05 + 0.6 * static_cast<double>(fps.num_samples()) / static_cast<double>(target));
    }
    report(0.65);

    int64_t iterations = 0;
    while (iterations < prm.max_flat_union_iterations) {
        ++iterations;
        const std::vector<i64> news = flat_union_step(fps, M, E_int, V_int);
        if (news.empty()) break;
        for (i64 v : news) fps.add_sample(v);
        report(0.65 + 0.3 * (1.0 - 1.0 / (1.0 + static_cast<double>(iterations))));
    }

    Mesh out = mesh_from_voronoi(M, fps);
    clean_up(out, prm.clean_small_components ? prm.area_fraction : 0.0, dist_threshold);
    report(1.0);
    return finish(out, fps.num_samples(), iterations);
}

}  // namespace rm
