#ifndef LIBERAFX_NUMBERS_H
#define LIBERAFX_NUMBERS_H

/* LIBERA FX C interface: numbers that an adapter needs itself and that are the same in every engine (#647). */

enum {
    LIBERA_MAX_INSTANCES_PER_GROUP = 4096,  /* of one Spawnable Group in one effect */
    LIBERA_MAX_TIME_SCALE = 1000000,
    LIBERA_MAX_BUDGET_VIEWS = 64,           /* cameras that a world measures the budget from */
    LIBERA_MAX_WORKER_THREADS = 15,         /* the lanes of LiberaThreads without the thread that asks */

    LIBERA_CLIP_STEPS_PER_SECOND = 30,      /* the preview of a clip: no step is longer than a 30th of a second, */
    LIBERA_CLIP_TOLERANCE_US = 100,         /* and key times are rounded: microseconds */

    LIBERA_SHARED_POINTS_ASK_FRAMES = 30,   /* how often to ask which shared Point Sets nobody publishes, */
    LIBERA_SHARED_POINTS_WAIT_FRAMES = 60,  /* and how long one of them may be away before you warn */
    LIBERA_BONE_SLOT_LOOK_AGAIN_FRAMES = 30,/* a bone or skeleton that is missing may come later */

    LIBERA_RENDER_VIEW_UNSEEN_MS = 5000,    /* no camera has drawn a Render View for so long: warn */
    LIBERA_LOD_CAMERA_FORGET_FRAMES = 60,   /* a camera that has gone */
    LIBERA_FAKE_LIGHT_IDLE_FRAMES = 120,    /* without a fake light: then its targets go */
    LIBERA_CPU_SCENE_DEPTH_SIDE = 256,      /* the copy of the scene depth for the CPU has at most so many texels a side */
    LIBERA_FLUID_GRID_IDLE_BYTES = 268435456, /* the grids that a pool keeps for the next fluid; the platform profile sets another number */
    LIBERA_FLUID_SURFACE_CELLS = 128,       /* the mesh of a water surface has at most so many cells a side */

    LIBERA_RADIAL_BLUR_FEWEST_TAPS = 8,
    LIBERA_RADIAL_BLUR_DEFAULT_TAPS = 24,
    LIBERA_RADIAL_BLUR_MOST_TAPS = 48
};

#endif
