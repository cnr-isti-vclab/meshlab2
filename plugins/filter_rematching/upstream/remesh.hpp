// SPDX-License-Identifier: MIT
// Internal C++ interface of the native ReMatching implementation.
#pragma once

#include <cstdint>
#include <vector>

namespace rm {

struct Params {
    int64_t num_samples = 1000;
    bool resample = false;
    bool clean_small_components = true;
    double area_fraction = 1e-2;
    double isophotic_weight = 0.0;
    int64_t max_flat_union_iterations = 200;
    uint32_t seed = 0;
    void (*progress)(double, void *) = nullptr;
    void *user_data = nullptr;
};

struct Result {
    std::vector<double> vertices;      // 3 * n
    std::vector<int64_t> faces;        // 3 * m
    std::vector<int64_t> corner_rows;  // row_width * m
    std::vector<int64_t> recipe_idx;   // 3 * n
    std::vector<double> recipe_w;      // 3 * n
    int row_width = 3;
    int64_t num_samples = 0;
    int64_t iterations = 0;
};

// Throws std::exception on invalid input.
Result remesh(const double *vertices, int64_t n_vertices, const int64_t *faces, int64_t n_faces,
              const int64_t *corner_rows, int row_width, const Params &params);

}  // namespace rm
