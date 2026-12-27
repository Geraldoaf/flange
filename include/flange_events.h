#ifndef FLANGE_EVENTS_H
#define FLANGE_EVENTS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FLANGE_EVENT_TEXT_MAX 128

/* Bitmask de modificadores de teclado (independente de layout). */
typedef enum {
    FLANGE_MOD_NONE  = 0,
    FLANGE_MOD_SHIFT = 1u << 0,
    FLANGE_MOD_CTRL  = 1u << 1,
    FLANGE_MOD_ALT   = 1u << 2,
    FLANGE_MOD_SUPER = 1u << 3,
    FLANGE_MOD_CAPS  = 1u << 4,
    FLANGE_MOD_NUM   = 1u << 5,
} FlangeModifiers;

typedef enum {
    FLANGE_THEME_UNKNOWN = 0,
    FLANGE_THEME_LIGHT   = 1,
    FLANGE_THEME_DARK    = 2,
} FlangeTheme;

typedef enum {
    FLANGE_CURSOR_DEFAULT     = 0,
    FLANGE_CURSOR_TEXT        = 1,
    FLANGE_CURSOR_WAIT        = 2,
    FLANGE_CURSOR_CROSSHAIR   = 3,
    FLANGE_CURSOR_PROGRESS    = 4,
    FLANGE_CURSOR_NWSE_RESIZE = 5,
    FLANGE_CURSOR_NESW_RESIZE = 6,
    FLANGE_CURSOR_EW_RESIZE   = 7,
    FLANGE_CURSOR_NS_RESIZE   = 8,
    FLANGE_CURSOR_MOVE        = 9,
    FLANGE_CURSOR_NOT_ALLOWED = 10,
    FLANGE_CURSOR_POINTER     = 11,
    FLANGE_CURSOR_COUNT       = 12,
} FlangeCursor;

/* Tipo de seletor de arquivos nativo (XDG Portal via SDL3). */
typedef enum {
    FLANGE_DIALOG_OPEN_FILE   = 0,
    FLANGE_DIALOG_SAVE_FILE   = 1,
    FLANGE_DIALOG_OPEN_FOLDER = 2,
} FlangeFileDialogKind;

typedef struct {
    const char *name;
    const char *pattern;
} FlangeFileFilter;

typedef void (*FlangeFileDialogCallback)(void *userdata,
                                         const char *const *filelist,
                                         int filter);

/* Resultado de hit-test para Client-Side Decorations (CSD / SDL_SetWindowHitTest). */
typedef enum {
    FLANGE_HIT_NORMAL             = 0,
    FLANGE_HIT_DRAGGABLE          = 1,
    FLANGE_HIT_RESIZE_TOPLEFT     = 2,
    FLANGE_HIT_RESIZE_TOP         = 3,
    FLANGE_HIT_RESIZE_TOPRIGHT    = 4,
    FLANGE_HIT_RESIZE_RIGHT       = 5,
    FLANGE_HIT_RESIZE_BOTTOMRIGHT = 6,
    FLANGE_HIT_RESIZE_BOTTOM      = 7,
    FLANGE_HIT_RESIZE_BOTTOMLEFT  = 8,
    FLANGE_HIT_RESIZE_LEFT        = 9,
} FlangeHitTestResult;

/* Callback de hit-test em coordenadas logicas relativas a janela. */
typedef FlangeHitTestResult (*FlangeHitTestFn)(int x, int y, void *userdata);

typedef enum {
    FLANGE_EVENT_NONE = 0,
    FLANGE_EVENT_QUIT,
    FLANGE_EVENT_WAKE,
    FLANGE_EVENT_RESIZED,
    FLANGE_EVENT_FOCUS_GAINED,
    FLANGE_EVENT_FOCUS_LOST,
    FLANGE_EVENT_SYSTEM_THEME_CHANGED,

    FLANGE_EVENT_KEY_DOWN,
    FLANGE_EVENT_KEY_UP,
    FLANGE_EVENT_TEXT_INPUT,
    FLANGE_EVENT_TEXT_EDITING,

    FLANGE_EVENT_MOUSE_MOTION,
    FLANGE_EVENT_MOUSE_DOWN,
    FLANGE_EVENT_MOUSE_UP,
    FLANGE_EVENT_MOUSE_WHEEL,

    FLANGE_EVENT_FINGER_DOWN,
    FLANGE_EVENT_FINGER_UP,
    FLANGE_EVENT_FINGER_MOTION,
    FLANGE_EVENT_PINCH_BEGIN,
    FLANGE_EVENT_PINCH_UPDATE,
    FLANGE_EVENT_PINCH_END,

    FLANGE_EVENT_PEN_PROXIMITY_IN,
    FLANGE_EVENT_PEN_PROXIMITY_OUT,
    FLANGE_EVENT_PEN_DOWN,
    FLANGE_EVENT_PEN_UP,
    FLANGE_EVENT_PEN_MOTION,
    FLANGE_EVENT_PEN_AXIS,

    FLANGE_EVENT_DROP_BEGIN,
    FLANGE_EVENT_DROP_FILE,
    FLANGE_EVENT_DROP_TEXT,
    FLANGE_EVENT_DROP_POSITION,
    FLANGE_EVENT_DROP_COMPLETE,
} FlangeEventType;

/* Evento POD autocontido e seguro para FFI (zero ponteiros transitorios). */
typedef struct {
    FlangeEventType type;
    uint32_t        window_id;
    uint64_t        timestamp_ns;

    uint32_t        modifiers;
    uint32_t        scancode;    /* codigo fisico da tecla */
    uint32_t        keysym;      /* codigo logico (layout-aware) */
    uint8_t         repeat;      /* 1 se for repeticao automatica */
    uint8_t         button;
    uint8_t         clicks;
    uint8_t         _pad0;

    float           x;           /* pos x / wheel x / nova largura */
    float           y;           /* pos y / wheel y / nova altura */
    float           dx;
    float           dy;
    float           pressure;    /* pressao [0..1] para toque/caneta */
    float           scale;       /* fator de escala de pinch-to-zoom */

    int32_t         axis;        /* eixo da caneta (SDL_PenAxis) */
    float           axis_value;
    uint32_t        device_id;

    int32_t         edit_start;
    int32_t         edit_length;

    FlangeTheme     theme;

    /* Payload UTF-8 para TEXT_INPUT, TEXT_EDITING, DROP_FILE e DROP_TEXT */
    char            text[FLANGE_EVENT_TEXT_MAX];
} FlangeEvent;

#ifdef __cplusplus
}
#endif

#endif /* FLANGE_EVENTS_H */
