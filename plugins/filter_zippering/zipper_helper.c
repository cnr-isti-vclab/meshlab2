/* Process entry point for the clipping and consensus routines from ZipPack. */
#define main zipper_upstream_main
#include "upstream/zipper.c"
#undef main

#include "upstream/edges.h"
#include "upstream/meshops.h"

#include <stdint.h>

#ifdef _MSC_VER
/* Match the POSIX 48-bit generator used for triangulation and consensus jitter. */
static uint64_t random_state = UINT64_C(0x1234abcd330e);

void srand48(long seed)
{
    random_state = ((uint64_t)(uint32_t)seed << 16) | UINT64_C(0x330e);
}

double drand48(void)
{
    random_state = (random_state * UINT64_C(0x5deece66d) + 11) & UINT64_C(0xffffffffffff);
    return random_state / 281474976710656.0;
}
#endif

/* Load an app-generated polygon PLY. Short relative names fit ZipPack's Scan::name. */
static Scan *read_scan(char *path)
{
    if (strlen(path) >= sizeof(scans[0]->name) || nscans >= SCAN_MAX || read_ply(path) != 0) {
        fprintf(stderr, "Cannot read scan %s.\n", path);
        exit(EXIT_FAILURE);
    }
    return scans[nscans - 1];
}

/* ZipPack 1.14's default Tcl merge, including its post-clip cleanup. */
static void clip_merge(Scan *reference, Scan *moving)
{
    puts("Removing redundant triangles");
    eat_edge_pair(reference, moving);
    puts("Clipping the seam");
    fix_bows(reference);
    fix_bows(moving);
    create_edge_list(reference->meshes[mesh_level]);
    gather_triangles(reference, moving);
    clip_triangles(reference, moving);

    puts("Cleaning the seam");
    fill_small_holes(reference);
    remove_cut_vertices(reference);
    remove_short_edges(reference, 0.333);
    Mesh *mesh = reference->meshes[mesh_level];
    for (int i = 0; i < mesh->ntris; ++i)
        mesh->tris[i]->mark = 0;
    clean_up_mesh(reference);
    fill_small_holes(reference);
}

int main(int argc, char **argv)
{
    /* Arguments: MODE SPACING OUTPUT REFERENCE [SCAN ...]. */
    if (argc < 6)
        return EXIT_FAILURE;
    char *end;
    const float spacing = strtof(argv[2], &end);
    if (end == argv[2] || *end != '\0' || !isfinite(spacing) || spacing <= 0.0f)
        return EXIT_FAILURE;

    setvbuf(stdout, NULL, _IOLBF, 0);
    init_parameters();
    set_zipper_resolution(spacing);
    mesh_level = 0;
    extern int write_intensity_flag;
    write_intensity_flag = 0;

    Scan *output = read_scan(argv[4]);
    if (strcmp(argv[1], "merge") == 0 && argc == 6) {
        clip_merge(output, read_scan(argv[5]));
    } else if (strcmp(argv[1], "consensus") == 0 && argc >= 7 && argc - 4 <= SCAN_MAX) {
        int use_loaded_mesh[SCAN_MAX];
        for (int i = 5; i < argc; ++i) {
            read_scan(argv[i]);
            use_loaded_mesh[i - 5] = 1;
        }
        srand48(1);
        puts("Computing consensus geometry");
        new_consensus_surface(output, scans + 1, use_loaded_mesh, nscans - 1, mesh_level);
        puts("Consensus complete");
    } else {
        return EXIT_FAILURE;
    }

    if (output->meshes[mesh_level]->ntris == 0) {
        fputs("ZipPack produced no triangles.\n", stderr);
        return EXIT_FAILURE;
    }
    write_ply(output, argv[3], 0);
    return EXIT_SUCCESS;
}
