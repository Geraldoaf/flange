#include "flange.h"
#include "flange_events.h"
#include <stdio.h>
#include <string.h>

static const char *theme_name(FlangeTheme theme) {
    switch (theme) {
        case FLANGE_THEME_LIGHT: return "light";
        case FLANGE_THEME_DARK:  return "dark";
        default:                 return "unknown";
    }
}

int main(void) {
    flange_set_app_metadata("Flange Input Demo", "0.1.0", "org.flange.input_demo");

    FlangeConfig cfg = {
        .title = "Flange - 04 Input",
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

    printf("Tema atual: %s\n", theme_name(flange_get_system_theme()));
    printf("Controles: [C] copiar clipboard, [V] colar clipboard, [T] alternar cursor, [ESC] sair\n");

    FlangeFrameDesc frame = {0};
    FlangeCursor current_cursor = FLANGE_CURSOR_DEFAULT;
    flange_set_cursor(current_cursor);
    flange_set_text_input_area(ctx, 20, 20, 300, 32, 0);
    flange_submit_frame(ctx, &frame);

    while (flange_wait_events(ctx)) {
        FlangeEvent ev;
        while (flange_poll_event(ctx, &ev)) {
            switch (ev.type) {
                case FLANGE_EVENT_SYSTEM_THEME_CHANGED:
                    printf("Tema alterado: %s\n", theme_name(ev.theme));
                    break;
                case FLANGE_EVENT_KEY_DOWN:
                    printf("KEY_DOWN scancode=%u keysym=0x%x mods=0x%x repeat=%u\n",
                           ev.scancode, ev.keysym, ev.modifiers, ev.repeat);
                    if (ev.keysym == 27u) { /* ESC */
                        flange_destroy(ctx);
                        return 0;
                    } else if (ev.keysym == 'c' || ev.keysym == 'C') {
                        flange_set_clipboard("Hello from libflange!");
                        printf("Clipboard definido.\n");
                    } else if (ev.keysym == 'v' || ev.keysym == 'V') {
                        char buf[256];
                        size_t n = flange_get_clipboard(buf, sizeof(buf));
                        printf("Clipboard (%zu bytes): %s\n", n, buf);
                    } else if (ev.keysym == 't' || ev.keysym == 'T') {
                        current_cursor = (FlangeCursor)((current_cursor + 1) % FLANGE_CURSOR_COUNT);
                        flange_set_cursor(current_cursor);
                        printf("Cursor alternado para %d\n", (int)current_cursor);
                    }
                    break;
                case FLANGE_EVENT_TEXT_INPUT:
                    printf("TEXT_INPUT: \"%s\"\n", ev.text);
                    break;
                case FLANGE_EVENT_TEXT_EDITING:
                    printf("TEXT_EDITING: \"%s\" start=%d len=%d\n",
                           ev.text, ev.edit_start, ev.edit_length);
                    break;
                case FLANGE_EVENT_MOUSE_WHEEL:
                    printf("MOUSE_WHEEL dx=%.2f dy=%.2f at (%.1f, %.1f)\n",
                           ev.dx, ev.dy, ev.x, ev.y);
                    break;
                case FLANGE_EVENT_DROP_FILE:
                    printf("DROP_FILE: %s\n", ev.text);
                    break;
                case FLANGE_EVENT_DROP_TEXT:
                    printf("DROP_TEXT: %s\n", ev.text);
                    break;
                case FLANGE_EVENT_RESIZED:
                    printf("RESIZED: %.0fx%.0f\n", ev.x, ev.y);
                    break;
                default:
                    break;
            }
        }
        flange_submit_frame(ctx, &frame);
    }

    flange_destroy(ctx);
    return 0;
}
