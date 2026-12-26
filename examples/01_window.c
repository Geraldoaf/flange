#include "flange.h"
#include <stdio.h>

int main(void) {
    FlangeConfig cfg = {
        .title = "Flange - 01 Window",
        .width = 800,
        .height = 600,
        .max_fps = 0,
        .transparent = false,
    };

    FlangeContext *ctx = NULL;
    FlangeResult res = flange_create(&cfg, &ctx);
    if (res != FLANGE_OK) {
        fprintf(stderr, "Erro ao criar contexto: %d\n", res);
        return 1;
    }

    printf("libflange %d.%d inicializada com sucesso!\n",
           FLANGE_VERSION_MAJOR, FLANGE_VERSION_MINOR);

    FlangeFrameDesc frame = {0};
    flange_submit_frame(ctx, &frame);
    while (flange_wait_events(ctx)) {
        flange_submit_frame(ctx, &frame);
    }
    flange_destroy(ctx);
    return 0;
}
