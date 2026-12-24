"""
Name:        patch_mesa.py
Description: puts the made-up Raspberry Pi 4's GPU (pi4.c) into Mesa's source, and has Mesa's v3d driver say what
             each of its jobs asks of the GPU
Version:     0.1.0
Created:     23-12-2026
Modified:    23-12-2026
Author:      Sebastian Toyos

Usage: python3 tools/pi4/patch_mesa.py MESA
  MESA  Mesa 25.2.8's source, unpacked (build.sh does it)

Each file patched is kept as it was beside it (.orig) and patched from that, so that it can be run again. What the
driver does stays as it is: which jobs it cuts a frame into, and where it waits. A draw's pixels are its rectangle's
(the viewport's for a strip, the triangles' area for triangles: none of the game's shaders' draws overlap the edge),
its instructions the fragment shader's as the driver's compiler made it (PI4_RUNS: fewer, where a pixel does not go
through it all).
"""
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent

RUNS = """/* The instructions a pixel runs of a shader that has 'size': PI4_RUNS ("785=85,1095=450"), a size within a
   twelfth of one there taken for it, in proportion; else all of them */
static unsigned
pi4_runs(unsigned size)
{
        const char *runs = getenv("PI4_RUNS");

        while (runs && *runs) {
                unsigned from = 0, to = 0;

                if (sscanf(runs, "%u=%u", &from, &to) == 2 && from &&
                    (size > from ? size - from : from - size) <= from / 12)
                        return size * to / from;
                runs = strchr(runs, ',');
                runs = runs ? runs + 1 : NULL;
        }
        return size;
}

/* The pixels a draw covers */
static double
pi4_pixels(struct v3d_context *v3d, const struct pipe_draw_info *info,
           const struct pipe_draw_start_count_bias *draw)
{
        const double width = fabsf(v3d->viewport.scale[0]) * 2;
        const double height = fabsf(v3d->viewport.scale[1]) * 2;
        const struct pipe_vertex_buffer *buffer = &v3d->vertexbuf.vb[0];
        const struct pipe_vertex_element *corner;
        const char *map;
        double area = 0;

        if (info->mode != MESA_PRIM_TRIANGLES || info->index_size ||
            !buffer->buffer.resource || !v3d->vtx->num_elements)
                return width * height;
        map = v3d_resource(buffer->buffer.resource)->bo->map;
        if (!map)
                return width * height;
        corner = &v3d->vtx->pipe[0];
        for (unsigned i = 0; i + 2 < draw->count; i += 3) {
                /* (the offset wraps round as the GPU's does) */
                const float *a = (const float *)(map + (uint32_t)(buffer->buffer_offset + corner->src_offset +
                                                                 (draw->start + i) * corner->src_stride));
                const float *b = (const float *)((const char *)a + corner->src_stride);
                const float *c = (const float *)((const char *)b + corner->src_stride);
                double triangle = fabs((double)(b[0] - a[0]) * (c[1] - a[1]) -
                                       (double)(c[0] - a[0]) * (b[1] - a[1])) / 2;

                /* (corners from -1 to 1; SDL's are in pixels) */
                if (fabsf(a[0]) <= 1.001f && fabsf(a[1]) <= 1.001f &&
                    fabsf(b[0]) <= 1.001f && fabsf(c[0]) <= 1.001f)
                        triangle *= width * height / 4;
                area += triangle;
        }
        return area;
}

static void
v3d_draw_vbo("""

DRAW = """        {
                /* (the made-up Pi 4's: what this draw asks) */
                const unsigned size = v3d->prog.fs->qpu_size / 8;
                const double pixels = pi4_pixels(v3d, info, &draws[0]);

                job->pi4_instructions += pixels * pi4_runs(size);
                if (strlen(job->pi4_what) < 30)
                        snprintf(job->pi4_what + strlen(job->pi4_what), 18, "%.0fk*%u ", pixels / 1000, size);
        }

"""

SUBMIT = """                int ret;
                {
                        /* (the made-up Pi 4's: pi4.c's struct) */
                        struct pi4_job { double instructions, bytes; int draws; char what[48]; } asks = { 0 };
                        static void (*tell)(const struct pi4_job *);
                        static bool looked;
                        const double pixels = job->draw_max_x > job->draw_min_x && job->draw_max_y > job->draw_min_y ?
                                (double)(job->draw_max_x - job->draw_min_x) * (job->draw_max_y - job->draw_min_y) : 0;

                        if (!looked) {
                                looked = true;
                                tell = dlsym(RTLD_DEFAULT, "pi4_job_asks");
                        }
                        asks.instructions = job->pi4_instructions;
                        asks.draws = job->draw_calls_queued;
                        for (int i = 0; i < job->nr_cbufs; i++) {
                                if (job->cbufs[i].texture) {
                                        const double bytes = pixels * v3d_resource(job->cbufs[i].texture)->cpp;

                                        asks.bytes += (job->load & (PIPE_CLEAR_COLOR0 << i) ? bytes : 0) +
                                                      (job->store & (PIPE_CLEAR_COLOR0 << i) ? bytes : 0);
                                }
                        }
                        snprintf(asks.what, sizeof(asks.what), "%s%s %s", job->load ? "L" : "-", job->store ? "S" : "-",
                                 job->pi4_what);
                        if (tell)
                                tell(&asks);
                }
"""

UPDATE = "        v3d_update_job_tlb_load_store(job);\n\n        if (indirect && indirect->buffer)\n                job->can"
SUBMITTED = "                ret = v3d_ioctl(v3d->fd, DRM_IOCTL_V3D_SUBMIT_CL"

PATCHES = {
    "../meson.build": [
        ("meson_version : '>= 1.4.0'", "meson_version : '>= 1.3.0'"),    # (Ubuntu 24.04's builds it as well)
    ],
    "broadcom/drm-shim/v3d_noop.c": [
        ("static int\nv3d_ioctl_create_bo", lambda old: (HERE / "pi4.c").read_text(encoding="utf-8") + "\n" + old),
        ("[DRM_V3D_SUBMIT_CL] = v3d_ioctl_noop", "[DRM_V3D_SUBMIT_CL] = pi4_submit"),
        ("[DRM_V3D_WAIT_BO] = v3d_ioctl_noop", "[DRM_V3D_WAIT_BO] = pi4_wait"),
    ],
    "gallium/drivers/v3d/v3d_context.h": [
        ("        struct drm_v3d_submit_cl submit;\n",
         lambda old: old + "        double pi4_instructions;\n        char pi4_what[48];\n"),
    ],
    "gallium/drivers/v3d/v3dx_draw.c": [
        ("static void\nv3d_draw_vbo(", RUNS),
        (UPDATE, DRAW + UPDATE),
    ],
    "gallium/drivers/v3d/v3d_job.c": [
        ("                int ret;\n" + SUBMITTED, SUBMIT + SUBMITTED),
        ("#include <xf86drm.h>", "#include <xf86drm.h>\n#include <dlfcn.h>"),
    ],
}


def main():
    source = Path(sys.argv[1]) / "src"
    for name, edits in PATCHES.items():
        path = source / name
        kept = path.with_name(path.name + ".orig")
        if not kept.exists():
            kept.write_bytes(path.read_bytes())
        text = kept.read_text(encoding="utf-8")
        for old, new in edits:
            if text.count(old) != 1:
                sys.exit(f"{name}: not the source this was made for (Mesa 25.2.8): {old.strip().splitlines()[0]}")
            text = text.replace(old, new(old) if callable(new) else new)
        if not path.exists() or path.read_text(encoding="utf-8") != text:
            path.write_text(text, encoding="utf-8")


if __name__ == "__main__":
    main()
