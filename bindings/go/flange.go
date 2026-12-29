package flange

/*
#cgo CFLAGS: -I${SRCDIR}/../../include -I${SRCDIR}/../../build/generated/include
#cgo LDFLAGS: -L${SRCDIR}/../../build -lflange -Wl,-rpath,${SRCDIR}/../../build
#include <stdlib.h>
#include "flange.h"
#include "flange_module.h"

static inline FlangeResult flange_submit_frame_raw(
    FlangeContext *ctx,
    const void *data, uint32_t size,
    uint32_t quad_offset, uint32_t quad_count,
    uint32_t glyph_offset, uint32_t glyph_count) {
    FlangeFrameDesc desc = {0};
    desc.data = data;
    desc.size = size;
    desc.quad_offset = quad_offset;
    desc.quad_count = quad_count;
    desc.glyph_offset = glyph_offset;
    desc.glyph_count = glyph_count;
    return flange_submit_frame(ctx, &desc);
}

static inline FlangeResult flange_submit_frame_clips_raw(
    FlangeContext *ctx,
    const void *data, uint32_t size,
    uint32_t quad_offset, uint32_t quad_count,
    uint32_t glyph_offset, uint32_t glyph_count,
    uint32_t clip_offset, uint32_t clip_count) {
    FlangeFrameDesc desc = {0};
    desc.data = data;
    desc.size = size;
    desc.quad_offset = quad_offset;
    desc.quad_count = quad_count;
    desc.glyph_offset = glyph_offset;
    desc.glyph_count = glyph_count;
    desc.clip_offset = clip_offset;
    desc.clip_count = clip_count;
    return flange_submit_frame(ctx, &desc);
}

static inline FlangeResult flange_submit_frame_ordered_raw(
    FlangeContext *ctx,
    const void *data, uint32_t size,
    uint32_t quad_offset, uint32_t quad_count,
    uint32_t glyph_offset, uint32_t glyph_count,
    uint32_t clip_offset, uint32_t clip_count,
    const FlangeDrawCmd *cmds, uint32_t cmd_count,
    float time_sec) {
    FlangeFrameDesc desc = {0};
    desc.data = data;
    desc.size = size;
    desc.quad_offset = quad_offset;
    desc.quad_count = quad_count;
    desc.glyph_offset = glyph_offset;
    desc.glyph_count = glyph_count;
    desc.clip_offset = clip_offset;
    desc.clip_count = clip_count;
    return flange_submit_frame_ordered(ctx, &desc, cmds, cmd_count, time_sec);
}

static inline FlangeResult flange_submit_frame_clip_radii_raw(
    FlangeContext *ctx,
    const void *data, uint32_t size,
    uint32_t quad_offset, uint32_t quad_count,
    uint32_t glyph_offset, uint32_t glyph_count,
    uint32_t clip_offset, uint32_t clip_count,
    uint32_t clip_radii_offset, uint32_t clip_radii_count) {
    FlangeFrameDesc desc = {0};
    desc.data = data;
    desc.size = size;
    desc.quad_offset = quad_offset;
    desc.quad_count = quad_count;
    desc.glyph_offset = glyph_offset;
    desc.glyph_count = glyph_count;
    desc.clip_offset = clip_offset;
    desc.clip_count = clip_count;
    desc.clip_radii_offset = clip_radii_offset;
    desc.clip_radii_count = clip_radii_count;
    return flange_submit_frame(ctx, &desc);
}

static inline FlangeResult flange_submit_frame_ordered_clip_radii_raw(
    FlangeContext *ctx,
    const void *data, uint32_t size,
    uint32_t quad_offset, uint32_t quad_count,
    uint32_t glyph_offset, uint32_t glyph_count,
    uint32_t clip_offset, uint32_t clip_count,
    uint32_t clip_radii_offset, uint32_t clip_radii_count,
    const FlangeDrawCmd *cmds, uint32_t cmd_count,
    float time_sec) {
    FlangeFrameDesc desc = {0};
    desc.data = data;
    desc.size = size;
    desc.quad_offset = quad_offset;
    desc.quad_count = quad_count;
    desc.glyph_offset = glyph_offset;
    desc.glyph_count = glyph_count;
    desc.clip_offset = clip_offset;
    desc.clip_count = clip_count;
    desc.clip_radii_offset = clip_radii_offset;
    desc.clip_radii_count = clip_radii_count;
    return flange_submit_frame_ordered(ctx, &desc, cmds, cmd_count, time_sec);
}
*/
import "C"
import (
	"fmt"
	"unsafe"
)

const (
	VersionMajor     = int(C.FLANGE_VERSION_MAJOR)
	VersionMinor     = int(C.FLANGE_VERSION_MINOR)
	ModuleABIVersion = uint32(C.FLANGE_MODULE_ABI_VERSION)

	QuadFlagShadow    uint32 = C.FLANGE_QUAD_FLAG_SHADOW
	QuadFlagGradient  uint32 = C.FLANGE_QUAD_FLAG_GRADIENT
	QuadFlagUndercurl uint32 = C.FLANGE_QUAD_FLAG_UNDERCURL
	QuadFlagArc       uint32 = C.FLANGE_QUAD_FLAG_ARC
)

type Modifiers uint32

const (
	ModNone  Modifiers = C.FLANGE_MOD_NONE
	ModShift Modifiers = C.FLANGE_MOD_SHIFT
	ModCtrl  Modifiers = C.FLANGE_MOD_CTRL
	ModAlt   Modifiers = C.FLANGE_MOD_ALT
	ModSuper Modifiers = C.FLANGE_MOD_SUPER
	ModCaps  Modifiers = C.FLANGE_MOD_CAPS
	ModNum   Modifiers = C.FLANGE_MOD_NUM
)

type Theme int32

const (
	ThemeUnknown Theme = C.FLANGE_THEME_UNKNOWN
	ThemeLight   Theme = C.FLANGE_THEME_LIGHT
	ThemeDark    Theme = C.FLANGE_THEME_DARK
)

type Cursor int32

const (
	CursorDefault    Cursor = C.FLANGE_CURSOR_DEFAULT
	CursorText       Cursor = C.FLANGE_CURSOR_TEXT
	CursorWait       Cursor = C.FLANGE_CURSOR_WAIT
	CursorCrosshair  Cursor = C.FLANGE_CURSOR_CROSSHAIR
	CursorProgress   Cursor = C.FLANGE_CURSOR_PROGRESS
	CursorNWSEResize Cursor = C.FLANGE_CURSOR_NWSE_RESIZE
	CursorNESWResize Cursor = C.FLANGE_CURSOR_NESW_RESIZE
	CursorEWResize   Cursor = C.FLANGE_CURSOR_EW_RESIZE
	CursorNSResize   Cursor = C.FLANGE_CURSOR_NS_RESIZE
	CursorMove       Cursor = C.FLANGE_CURSOR_MOVE
	CursorNotAllowed Cursor = C.FLANGE_CURSOR_NOT_ALLOWED
	CursorPointer    Cursor = C.FLANGE_CURSOR_POINTER
)

type EventType int32

const (
	EventNone               EventType = C.FLANGE_EVENT_NONE
	EventQuit               EventType = C.FLANGE_EVENT_QUIT
	EventWake               EventType = C.FLANGE_EVENT_WAKE
	EventResized            EventType = C.FLANGE_EVENT_RESIZED
	EventFocusGained        EventType = C.FLANGE_EVENT_FOCUS_GAINED
	EventFocusLost          EventType = C.FLANGE_EVENT_FOCUS_LOST
	EventSystemThemeChanged EventType = C.FLANGE_EVENT_SYSTEM_THEME_CHANGED
	EventKeyDown            EventType = C.FLANGE_EVENT_KEY_DOWN
	EventKeyUp              EventType = C.FLANGE_EVENT_KEY_UP
	EventTextInput          EventType = C.FLANGE_EVENT_TEXT_INPUT
	EventTextEditing        EventType = C.FLANGE_EVENT_TEXT_EDITING
	EventMouseMotion        EventType = C.FLANGE_EVENT_MOUSE_MOTION
	EventMouseDown          EventType = C.FLANGE_EVENT_MOUSE_DOWN
	EventMouseUp            EventType = C.FLANGE_EVENT_MOUSE_UP
	EventMouseWheel         EventType = C.FLANGE_EVENT_MOUSE_WHEEL
	EventDropBegin          EventType = C.FLANGE_EVENT_DROP_BEGIN
	EventDropFile           EventType = C.FLANGE_EVENT_DROP_FILE
	EventDropText           EventType = C.FLANGE_EVENT_DROP_TEXT
	EventDropComplete       EventType = C.FLANGE_EVENT_DROP_COMPLETE
)

type Event struct {
	Type        EventType
	WindowID    uint32
	TimestampNS uint64
	Modifiers   Modifiers
	Scancode    uint32
	Keysym      uint32
	Repeat      bool
	Button      uint8
	Clicks      uint8
	X, Y        float32
	DX, DY      float32
	Pressure    float32
	Scale       float32
	Theme       Theme
	Text        string
}

type Handle struct {
	Index      uint32
	Generation uint32
}

type Rect struct {
	X, Y, W, H float32
}

type Color struct {
	R, G, B, A float32
}

// ColorFromHex converts 0xRRGGBBAA (sRGB) to a Flange Color.
func ColorFromHex(rgba uint32) Color {
	return Color{
		R: float32((rgba>>24)&0xFF) / 255.0,
		G: float32((rgba>>16)&0xFF) / 255.0,
		B: float32((rgba>>8)&0xFF) / 255.0,
		A: float32(rgba&0xFF) / 255.0,
	}
}

// ColorFromRGBHex converts 0xRRGGBB (sRGB) to an opaque Flange Color.
func ColorFromRGBHex(rgb uint32) Color {
	return ColorFromHex((rgb << 8) | 0xFF)
}

type Quad struct {
	Bounds       Rect
	CornerRadii  [4]float32
	BorderWidths [4]float32
	BgColor      Color
	BorderColor  Color
	ClipID       uint32
	Flags        uint32
	Pad          [2]uint32 /* padding explícito de 8 bytes -> fecha 96 bytes (ou args de sombra/gradiente/undercurl/arc) */
}

type Glyph struct {
	Bounds Rect
	UV     Rect
	Color  Color
}

type DrawCmdKind int32

const (
	DrawCmdQuads           DrawCmdKind = C.FLANGE_DRAW_CMD_QUADS
	DrawCmdGlyphs          DrawCmdKind = C.FLANGE_DRAW_CMD_GLYPHS
	DrawCmdImages          DrawCmdKind = C.FLANGE_DRAW_CMD_IMAGES
	DrawCmdPostRegionBegin DrawCmdKind = C.FLANGE_DRAW_CMD_POST_REGION_BEGIN
	DrawCmdPostRegionEnd   DrawCmdKind = C.FLANGE_DRAW_CMD_POST_REGION_END
)

// BeginPostRegionCmd creates a command that redirects subsequent draw commands
// into an offscreen target of size (w, h), runs active post shaders on it, and
// composites the result back onto the swapchain at (x, y, w, h).
func BeginPostRegionCmd(x, y, w, h float32) DrawCmd {
	return DrawCmd{
		Kind:   DrawCmdPostRegionBegin,
		Bounds: Rect{X: x, Y: y, W: w, H: h},
	}
}

// BeginPostRegionWithEffectCmd redirects subsequent draw commands into an
// offscreen target of size (w, h), runs the specified post effect on it, and
// composites the result back onto the swapchain at (x, y, w, h).
func BeginPostRegionWithEffectCmd(x, y, w, h float32, effect Handle) DrawCmd {
	return DrawCmd{
		Kind:        DrawCmdPostRegionBegin,
		ImageHandle: effect,
		Bounds:      Rect{X: x, Y: y, W: w, H: h},
	}
}

// EndPostRegionCmd closes a regional post-processing block started by BeginPostRegionCmd.
func EndPostRegionCmd() DrawCmd {
	return DrawCmd{
		Kind: DrawCmdPostRegionEnd,
	}
}

type DrawCmd struct {
	Kind        DrawCmdKind
	First       uint32
	Count       uint32
	ClipID      uint32
	ImageHandle Handle
	Bounds      Rect
	UV          Rect
	CornerRadii [4]float32
	Tint        Color
}

func init() {
	if unsafe.Sizeof(Quad{}) != 96 {
		panic("flange: tamanho de Quad diverge do ABI C (esperado 96)")
	}
	if unsafe.Sizeof(Glyph{}) != 48 {
		panic("flange: tamanho de Glyph diverge do ABI C (esperado 48)")
	}
}

// CheckABI verifies at runtime that the linked libflange.so matches the
// compiled module ABI version constant from flange_module.h.
func CheckABI() error {
	runtimeABI := uint32(C.flange_module_abi_version())
	if runtimeABI != ModuleABIVersion {
		return fmt.Errorf("flange: ABI mismatch (compiled=%d, runtime=%d)", ModuleABIVersion, runtimeABI)
	}
	return nil
}

func SetAppMetadata(appName, appVersion, appID string) bool {
	cn := C.CString(appName)
	cv := C.CString(appVersion)
	ci := C.CString(appID)
	defer C.free(unsafe.Pointer(cn))
	defer C.free(unsafe.Pointer(cv))
	defer C.free(unsafe.Pointer(ci))
	return bool(C.flange_set_app_metadata(cn, cv, ci))
}

func GetSystemTheme() Theme {
	return Theme(C.flange_get_system_theme())
}

func SetClipboard(utf8 string) bool {
	cs := C.CString(utf8)
	defer C.free(unsafe.Pointer(cs))
	return bool(C.flange_set_clipboard(cs))
}

func GetClipboard() string {
	var buf [65536]byte
	n := C.flange_get_clipboard((*C.char)(unsafe.Pointer(&buf[0])), C.size_t(len(buf)))
	if n == 0 {
		return ""
	}
	return C.GoString((*C.char)(unsafe.Pointer(&buf[0])))
}

func SetCursor(cursor Cursor) bool {
	return bool(C.flange_set_cursor(C.FlangeCursor(cursor)))
}

type Config struct {
	Title             string
	Width             uint32
	Height            uint32
	MaxFPS            uint32
	Transparent       bool
	Borderless        bool
	PreferDiscreteGPU bool
}

type Context struct {
	ptr *C.FlangeContext
}

func Create(cfg Config) (*Context, error) {
	cTitle := C.CString(cfg.Title)
	defer C.free(unsafe.Pointer(cTitle))

	cCfg := C.FlangeConfig{
		title:       cTitle,
		width:       C.uint32_t(cfg.Width),
		height:      C.uint32_t(cfg.Height),
		max_fps:     C.uint32_t(cfg.MaxFPS),
		transparent:         C.bool(cfg.Transparent),
		borderless:          C.bool(cfg.Borderless),
		prefer_discrete_gpu: C.bool(cfg.PreferDiscreteGPU),
	}

	var ptr *C.FlangeContext
	if res := C.flange_create(&cCfg, &ptr); res != C.FLANGE_OK {
		return nil, fmt.Errorf("flange_create falhou: %d", int(res))
	}
	return &Context{ptr: ptr}, nil
}

func (c *Context) Destroy() {
	if c.ptr != nil {
		C.flange_destroy(c.ptr)
		c.ptr = nil
	}
}

func (c *Context) SetBackdropBlur(enabled bool) bool {
	if c.ptr == nil {
		return false
	}
	return bool(C.flange_window_set_backdrop_blur(c.ptr, C.bool(enabled)))
}

func (c *Context) SetBackdropBlurEx(enabled bool, cornerRadius float32) bool {
	if c.ptr == nil {
		return false
	}
	return bool(C.flange_window_set_backdrop_blur_ex(c.ptr, C.bool(enabled), C.float(cornerRadius)))
}

func (c *Context) WaitEvents() bool { return bool(C.flange_wait_events(c.ptr)) }
func (c *Context) Wake()            { C.flange_wake(c.ptr) }
func (c *Context) RequestRedraw()   { C.flange_request_redraw(c.ptr) }

func (c *Context) PollEvent() (Event, bool) {
	var ce C.FlangeEvent
	if !bool(C.flange_poll_event(c.ptr, &ce)) {
		return Event{}, false
	}
	ev := Event{
		Type:        EventType(ce._type),
		WindowID:    uint32(ce.window_id),
		TimestampNS: uint64(ce.timestamp_ns),
		Modifiers:   Modifiers(ce.modifiers),
		Scancode:    uint32(ce.scancode),
		Keysym:      uint32(ce.keysym),
		Repeat:      ce.repeat != 0,
		Button:      uint8(ce.button),
		Clicks:      uint8(ce.clicks),
		X:           float32(ce.x),
		Y:           float32(ce.y),
		DX:          float32(ce.dx),
		DY:          float32(ce.dy),
		Pressure:    float32(ce.pressure),
		Scale:       float32(ce.scale),
		Theme:       Theme(ce.theme),
	}
	if ce.text[0] != 0 {
		ev.Text = C.GoString(&ce.text[0])
	}
	return ev, true
}

func (c *Context) SetTitle(title string) {
	cs := C.CString(title)
	defer C.free(unsafe.Pointer(cs))
	C.flange_window_set_title(c.ptr, cs)
}

func (c *Context) SetMinSize(minW, minH uint32) {
	C.flange_window_set_min_size(c.ptr, C.uint32_t(minW), C.uint32_t(minH))
}

func (c *Context) Minimize()             { C.flange_window_minimize(c.ptr) }
func (c *Context) ToggleMaximize()       { C.flange_window_toggle_maximize(c.ptr) }
func (c *Context) SetFullscreen(on bool) { C.flange_window_set_fullscreen(c.ptr, C.bool(on)) }

func (c *Context) SetWindowIcon(width, height uint32, rgba []byte) error {
	if width == 0 || height == 0 || uint64(len(rgba)) < uint64(width)*uint64(height)*4 {
		return fmt.Errorf("flange: buffer RGBA invalido para icone (%d bytes para %dx%d)", len(rgba), width, height)
	}
	res := C.flange_window_set_icon(c.ptr, C.uint32_t(width), C.uint32_t(height), unsafe.Pointer(&rgba[0]))
	if res != C.FLANGE_OK {
		return fmt.Errorf("flange_window_set_icon falhou: %d", int(res))
	}
	return nil
}

func (c *Context) SubmitRaw(arena []byte, size, quadOff, quadCnt, glyphOff, glyphCnt uint32) error {
	var data unsafe.Pointer
	if len(arena) > 0 {
		data = unsafe.Pointer(&arena[0])
	}
	res := C.flange_submit_frame_raw(
		c.ptr, data, C.uint32_t(size),
		C.uint32_t(quadOff), C.uint32_t(quadCnt),
		C.uint32_t(glyphOff), C.uint32_t(glyphCnt),
	)
	if res != C.FLANGE_OK {
		return fmt.Errorf("flange_submit_frame falhou: %d", int(res))
	}
	return nil
}

func (c *Context) SubmitOrdered(arena []byte, size, quadOff, quadCnt, glyphOff, glyphCnt, clipOff, clipCnt uint32, cmds []DrawCmd, timeSec float32) error {
	var data unsafe.Pointer
	if len(arena) > 0 {
		data = unsafe.Pointer(&arena[0])
	}
	var cCmds []C.FlangeDrawCmd
	var cmdPtr *C.FlangeDrawCmd
	if len(cmds) > 0 {
		cCmds = make([]C.FlangeDrawCmd, len(cmds))
		for i, cmd := range cmds {
			cCmds[i] = C.FlangeDrawCmd{
				kind:  C.FlangeDrawCmdKind(cmd.Kind),
				first: C.uint32_t(cmd.First),
				count: C.uint32_t(cmd.Count),
				clip_id: C.uint32_t(cmd.ClipID),
				image_handle: C.FlangeHandle{
					index:      C.uint32_t(cmd.ImageHandle.Index),
					generation: C.uint32_t(cmd.ImageHandle.Generation),
				},
				bounds: C.FlangeRect{x: C.float(cmd.Bounds.X), y: C.float(cmd.Bounds.Y), w: C.float(cmd.Bounds.W), h: C.float(cmd.Bounds.H)},
				uv:     C.FlangeRect{x: C.float(cmd.UV.X), y: C.float(cmd.UV.Y), w: C.float(cmd.UV.W), h: C.float(cmd.UV.H)},
				corner_radii: [4]C.float{
					C.float(cmd.CornerRadii[0]), C.float(cmd.CornerRadii[1]),
					C.float(cmd.CornerRadii[2]), C.float(cmd.CornerRadii[3]),
				},
				tint: C.FlangeColor{r: C.float(cmd.Tint.R), g: C.float(cmd.Tint.G), b: C.float(cmd.Tint.B), a: C.float(cmd.Tint.A)},
			}
		}
		cmdPtr = &cCmds[0]
	}
	res := C.flange_submit_frame_ordered_raw(
		c.ptr, data, C.uint32_t(size),
		C.uint32_t(quadOff), C.uint32_t(quadCnt),
		C.uint32_t(glyphOff), C.uint32_t(glyphCnt),
		C.uint32_t(clipOff), C.uint32_t(clipCnt),
		cmdPtr, C.uint32_t(len(cCmds)), C.float(timeSec),
	)
	if res != C.FLANGE_OK {
		return fmt.Errorf("flange_submit_frame_ordered falhou: %d", int(res))
	}
	return nil
}

type FontStyle struct {
	Weight uint32
	Italic bool
}

type TextStyle struct {
	LetterSpacing float32
	LineHeight    float32
}

type TextLine struct {
	ByteOffset uint32
	ByteLen    uint32
	Width      float32
}

func (c *Context) SubmitFrameWithClipRadii(arena []byte, size, quadOff, quadCnt, glyphOff, glyphCnt, clipOff, clipCnt, clipRadiiOff, clipRadiiCnt uint32) error {
	var data unsafe.Pointer
	if len(arena) > 0 {
		data = unsafe.Pointer(&arena[0])
	}
	res := C.flange_submit_frame_clip_radii_raw(
		c.ptr, data, C.uint32_t(size),
		C.uint32_t(quadOff), C.uint32_t(quadCnt),
		C.uint32_t(glyphOff), C.uint32_t(glyphCnt),
		C.uint32_t(clipOff), C.uint32_t(clipCnt),
		C.uint32_t(clipRadiiOff), C.uint32_t(clipRadiiCnt),
	)
	if res != C.FLANGE_OK {
		return fmt.Errorf("flange_submit_frame falhou: %d", int(res))
	}
	return nil
}

func (c *Context) SubmitOrderedWithClipRadii(arena []byte, size, quadOff, quadCnt, glyphOff, glyphCnt, clipOff, clipCnt, clipRadiiOff, clipRadiiCnt uint32, cmds []DrawCmd, timeSec float32) error {
	var data unsafe.Pointer
	if len(arena) > 0 {
		data = unsafe.Pointer(&arena[0])
	}
	var cCmds []C.FlangeDrawCmd
	var cmdPtr *C.FlangeDrawCmd
	if len(cmds) > 0 {
		cCmds = make([]C.FlangeDrawCmd, len(cmds))
		for i, cmd := range cmds {
			cCmds[i] = C.FlangeDrawCmd{
				kind:    C.FlangeDrawCmdKind(cmd.Kind),
				first:   C.uint32_t(cmd.First),
				count:   C.uint32_t(cmd.Count),
				clip_id: C.uint32_t(cmd.ClipID),
				image_handle: C.FlangeHandle{
					index:      C.uint32_t(cmd.ImageHandle.Index),
					generation: C.uint32_t(cmd.ImageHandle.Generation),
				},
				bounds: C.FlangeRect{x: C.float(cmd.Bounds.X), y: C.float(cmd.Bounds.Y), w: C.float(cmd.Bounds.W), h: C.float(cmd.Bounds.H)},
				uv:     C.FlangeRect{x: C.float(cmd.UV.X), y: C.float(cmd.UV.Y), w: C.float(cmd.UV.W), h: C.float(cmd.UV.H)},
				corner_radii: [4]C.float{
					C.float(cmd.CornerRadii[0]), C.float(cmd.CornerRadii[1]),
					C.float(cmd.CornerRadii[2]), C.float(cmd.CornerRadii[3]),
				},
				tint: C.FlangeColor{r: C.float(cmd.Tint.R), g: C.float(cmd.Tint.G), b: C.float(cmd.Tint.B), a: C.float(cmd.Tint.A)},
			}
		}
		cmdPtr = &cCmds[0]
	}
	res := C.flange_submit_frame_ordered_clip_radii_raw(
		c.ptr, data, C.uint32_t(size),
		C.uint32_t(quadOff), C.uint32_t(quadCnt),
		C.uint32_t(glyphOff), C.uint32_t(glyphCnt),
		C.uint32_t(clipOff), C.uint32_t(clipCnt),
		C.uint32_t(clipRadiiOff), C.uint32_t(clipRadiiCnt),
		cmdPtr, C.uint32_t(len(cCmds)), C.float(timeSec),
	)
	if res != C.FLANGE_OK {
		return fmt.Errorf("flange_submit_frame_ordered falhou: %d", int(res))
	}
	return nil
}

func (c *Context) FontPrimary() Handle {
	h := C.flange_font_primary(c.ptr)
	return Handle{Index: uint32(h.index), Generation: uint32(h.generation)}
}

func (c *Context) FontLoadFamily(family string, pxSize uint32, displayScale float32) (Handle, error) {
	cf := C.CString(family)
	defer C.free(unsafe.Pointer(cf))
	var ch C.FlangeHandle
	res := C.flange_font_load_family(c.ptr, cf, C.uint32_t(pxSize), C.float(displayScale), &ch)
	if res != C.FLANGE_OK {
		return Handle{}, fmt.Errorf("flange_font_load_family falhou: %d", int(res))
	}
	return Handle{Index: uint32(ch.index), Generation: uint32(ch.generation)}, nil
}

func (c *Context) FontLoadFamilyEx(family string, pxSize uint32, displayScale float32, style FontStyle) (Handle, error) {
	cf := C.CString(family)
	defer C.free(unsafe.Pointer(cf))
	cs := C.FlangeFontStyle{weight: C.uint32_t(style.Weight), italic: C.bool(style.Italic)}
	var ch C.FlangeHandle
	res := C.flange_font_load_family_ex(c.ptr, cf, C.uint32_t(pxSize), C.float(displayScale), &cs, &ch)
	if res != C.FLANGE_OK {
		return Handle{}, fmt.Errorf("flange_font_load_family_ex falhou: %d", int(res))
	}
	return Handle{Index: uint32(ch.index), Generation: uint32(ch.generation)}, nil
}

func (c *Context) FontLoadFile(path string, pxSize uint32, displayScale float32) (Handle, error) {
	cp := C.CString(path)
	defer C.free(unsafe.Pointer(cp))
	var ch C.FlangeHandle
	res := C.flange_font_load_file(c.ptr, cp, C.uint32_t(pxSize), C.float(displayScale), &ch)
	if res != C.FLANGE_OK {
		return Handle{}, fmt.Errorf("flange_font_load_file falhou: %d", int(res))
	}
	return Handle{Index: uint32(ch.index), Generation: uint32(ch.generation)}, nil
}

func (c *Context) FontLoadFileEx(path string, pxSize uint32, displayScale float32, style FontStyle) (Handle, error) {
	cp := C.CString(path)
	defer C.free(unsafe.Pointer(cp))
	cs := C.FlangeFontStyle{weight: C.uint32_t(style.Weight), italic: C.bool(style.Italic)}
	var ch C.FlangeHandle
	res := C.flange_font_load_file_ex(c.ptr, cp, C.uint32_t(pxSize), C.float(displayScale), &cs, &ch)
	if res != C.FLANGE_OK {
		return Handle{}, fmt.Errorf("flange_font_load_file_ex falhou: %d", int(res))
	}
	return Handle{Index: uint32(ch.index), Generation: uint32(ch.generation)}, nil
}

func (c *Context) FontLoadMemory(data []byte, pxSize uint32, displayScale float32) (Handle, error) {
	if len(data) == 0 {
		return Handle{}, fmt.Errorf("flange: dados de fonte vazios")
	}
	var ch C.FlangeHandle
	res := C.flange_font_load_memory(c.ptr, (*C.uint8_t)(unsafe.Pointer(&data[0])), C.size_t(len(data)), C.uint32_t(pxSize), C.float(displayScale), &ch)
	if res != C.FLANGE_OK {
		return Handle{}, fmt.Errorf("flange_font_load_memory falhou: %d", int(res))
	}
	return Handle{Index: uint32(ch.index), Generation: uint32(ch.generation)}, nil
}

func (c *Context) FontLoadMemoryEx(data []byte, pxSize uint32, displayScale float32, style FontStyle) (Handle, error) {
	if len(data) == 0 {
		return Handle{}, fmt.Errorf("flange: dados de fonte vazios")
	}
	cs := C.FlangeFontStyle{weight: C.uint32_t(style.Weight), italic: C.bool(style.Italic)}
	var ch C.FlangeHandle
	res := C.flange_font_load_memory_ex(c.ptr, (*C.uint8_t)(unsafe.Pointer(&data[0])), C.size_t(len(data)), C.uint32_t(pxSize), C.float(displayScale), &cs, &ch)
	if res != C.FLANGE_OK {
		return Handle{}, fmt.Errorf("flange_font_load_memory_ex falhou: %d", int(res))
	}
	return Handle{Index: uint32(ch.index), Generation: uint32(ch.generation)}, nil
}

func (c *Context) FontHasGlyph(h Handle, codepoint rune) bool {
	ch := C.FlangeHandle{index: C.uint32_t(h.Index), generation: C.uint32_t(h.Generation)}
	return bool(C.flange_font_has_glyph(c.ptr, ch, C.uint32_t(codepoint)))
}

func (c *Context) FontUnload(h Handle) {
	C.flange_font_unload_handle(c.ptr, C.FlangeHandle{index: C.uint32_t(h.Index), generation: C.uint32_t(h.Generation)})
}

func (c *Context) FontSetDisplayScale(h Handle, displayScale float32) error {
	ch := C.FlangeHandle{index: C.uint32_t(h.Index), generation: C.uint32_t(h.Generation)}
	if res := C.flange_font_set_display_scale(c.ptr, ch, C.float(displayScale)); res != C.FLANGE_OK {
		return fmt.Errorf("flange_font_set_display_scale falhou: %d", int(res))
	}
	return nil
}

func (c *Context) FontMetrics(h Handle) (ascent, descent, lineHeight float32, ok bool) {
	var a, d, lh C.float
	ok = bool(C.flange_font_metrics(c.ptr, C.FlangeHandle{index: C.uint32_t(h.Index), generation: C.uint32_t(h.Generation)}, &a, &d, &lh))
	return float32(a), float32(d), float32(lh), ok
}

func (c *Context) MeasureText(h Handle, utf8 string) (width, height float32, ok bool) {
	cs := C.CString(utf8)
	defer C.free(unsafe.Pointer(cs))
	var w, ht C.float
	ok = bool(C.flange_measure_text(c.ptr, C.FlangeHandle{index: C.uint32_t(h.Index), generation: C.uint32_t(h.Generation)}, cs, &w, &ht))
	return float32(w), float32(ht), ok
}

func (c *Context) MeasureTextEx(h Handle, utf8 string, style TextStyle) (width, height float32, ok bool) {
	cs := C.CString(utf8)
	defer C.free(unsafe.Pointer(cs))
	ts := C.FlangeTextStyle{letter_spacing: C.float(style.LetterSpacing), line_height: C.float(style.LineHeight)}
	var w, ht C.float
	ok = bool(C.flange_measure_text_ex(c.ptr, C.FlangeHandle{index: C.uint32_t(h.Index), generation: C.uint32_t(h.Generation)}, cs, &ts, &w, &ht))
	return float32(w), float32(ht), ok
}

func (c *Context) EllipsizeTextEx(h Handle, utf8 string, maxWidth float32, style TextStyle) string {
	cs := C.CString(utf8)
	defer C.free(unsafe.Pointer(cs))
	ts := C.FlangeTextStyle{letter_spacing: C.float(style.LetterSpacing), line_height: C.float(style.LineHeight)}
	cap := len(utf8) + 16
	buf := make([]byte, cap)
	n := C.flange_ellipsize_text_ex(c.ptr, C.FlangeHandle{index: C.uint32_t(h.Index), generation: C.uint32_t(h.Generation)}, cs, C.float(maxWidth), &ts, (*C.char)(unsafe.Pointer(&buf[0])), C.uint32_t(cap))
	return string(buf[:n])
}

func (c *Context) TextHitTestEx(h Handle, utf8 string, targetX float32, style TextStyle) uint32 {
	cs := C.CString(utf8)
	defer C.free(unsafe.Pointer(cs))
	ts := C.FlangeTextStyle{letter_spacing: C.float(style.LetterSpacing), line_height: C.float(style.LineHeight)}
	return uint32(C.flange_text_hit_test_ex(c.ptr, C.FlangeHandle{index: C.uint32_t(h.Index), generation: C.uint32_t(h.Generation)}, cs, C.float(targetX), &ts))
}

func (c *Context) TextCursorXEx(h Handle, utf8 string, byteOffset uint32, style TextStyle) float32 {
	cs := C.CString(utf8)
	defer C.free(unsafe.Pointer(cs))
	ts := C.FlangeTextStyle{letter_spacing: C.float(style.LetterSpacing), line_height: C.float(style.LineHeight)}
	return float32(C.flange_text_cursor_x_ex(c.ptr, C.FlangeHandle{index: C.uint32_t(h.Index), generation: C.uint32_t(h.Generation)}, cs, C.uint32_t(byteOffset), &ts))
}

func (c *Context) WrapText(h Handle, utf8 string, maxWidth float32, maxLines uint32) []TextLine {
	return c.WrapTextEx(h, utf8, maxWidth, TextStyle{}, maxLines)
}

func (c *Context) WrapTextEx(h Handle, utf8 string, maxWidth float32, style TextStyle, maxLines uint32) []TextLine {
	if maxLines == 0 {
		return nil
	}
	cs := C.CString(utf8)
	defer C.free(unsafe.Pointer(cs))
	ts := C.FlangeTextStyle{letter_spacing: C.float(style.LetterSpacing), line_height: C.float(style.LineHeight)}
	cLines := make([]C.FlangeTextLine, maxLines)
	n := uint32(C.flange_wrap_text_ex(c.ptr, C.FlangeHandle{index: C.uint32_t(h.Index), generation: C.uint32_t(h.Generation)}, cs, C.float(maxWidth), &ts, &cLines[0], C.uint32_t(maxLines)))
	out := make([]TextLine, n)
	for i := uint32(0); i < n; i++ {
		out[i] = TextLine{
			ByteOffset: uint32(cLines[i].byte_offset),
			ByteLen:    uint32(cLines[i].byte_len),
			Width:      float32(cLines[i].width),
		}
	}
	return out
}

func (c *Context) ShapeTextMultiline(h Handle, utf8 string, x, firstBaselineY, maxWidth float32, color Color, style TextStyle, dst []Glyph) (glyphCount uint32, totalHeight float32) {
	if len(dst) == 0 {
		return 0, 0
	}
	cStr := C.CString(utf8)
	defer C.free(unsafe.Pointer(cStr))
	cCol := C.FlangeColor{r: C.float(color.R), g: C.float(color.G), b: C.float(color.B), a: C.float(color.A)}
	ch := C.FlangeHandle{index: C.uint32_t(h.Index), generation: C.uint32_t(h.Generation)}
	ts := C.FlangeTextStyle{letter_spacing: C.float(style.LetterSpacing), line_height: C.float(style.LineHeight)}
	var th C.float
	n := uint32(C.flange_shape_text_multiline(
		c.ptr, ch, cStr, C.float(x), C.float(firstBaselineY), C.float(maxWidth),
		cCol, &ts, (*C.FlangeGlyph)(unsafe.Pointer(&dst[0])), C.uint32_t(len(dst)), &th,
	))
	return n, float32(th)
}

func (c *Context) ShapeText(utf8 string, x, baselineY float32, color Color, dst []Glyph) uint32 {
	if len(dst) == 0 {
		return 0
	}
	cStr := C.CString(utf8)
	defer C.free(unsafe.Pointer(cStr))

	cCol := C.FlangeColor{r: C.float(color.R), g: C.float(color.G), b: C.float(color.B), a: C.float(color.A)}
	return uint32(C.flange_shape_text(
		c.ptr, cStr, C.float(x), C.float(baselineY), cCol,
		(*C.FlangeGlyph)(unsafe.Pointer(&dst[0])), C.uint32_t(len(dst)),
	))
}

func (c *Context) ShapeTextFont(h Handle, utf8 string, x, baselineY float32, color Color, dst []Glyph) uint32 {
	if len(dst) == 0 {
		return 0
	}
	cStr := C.CString(utf8)
	defer C.free(unsafe.Pointer(cStr))

	cCol := C.FlangeColor{r: C.float(color.R), g: C.float(color.G), b: C.float(color.B), a: C.float(color.A)}
	ch := C.FlangeHandle{index: C.uint32_t(h.Index), generation: C.uint32_t(h.Generation)}
	return uint32(C.flange_shape_text_font(
		c.ptr, ch, cStr, C.float(x), C.float(baselineY), cCol,
		(*C.FlangeGlyph)(unsafe.Pointer(&dst[0])), C.uint32_t(len(dst)),
	))
}

func (c *Context) ShapeTextFontEx(h Handle, utf8 string, x, baselineY float32, color Color, style TextStyle, dst []Glyph) uint32 {
	if len(dst) == 0 {
		return 0
	}
	cStr := C.CString(utf8)
	defer C.free(unsafe.Pointer(cStr))

	cCol := C.FlangeColor{r: C.float(color.R), g: C.float(color.G), b: C.float(color.B), a: C.float(color.A)}
	ch := C.FlangeHandle{index: C.uint32_t(h.Index), generation: C.uint32_t(h.Generation)}
	ts := C.FlangeTextStyle{letter_spacing: C.float(style.LetterSpacing), line_height: C.float(style.LineHeight)}
	return uint32(C.flange_shape_text_font_ex(
		c.ptr, ch, cStr, C.float(x), C.float(baselineY), cCol, &ts,
		(*C.FlangeGlyph)(unsafe.Pointer(&dst[0])), C.uint32_t(len(dst)),
	))
}

func (c *Context) PostSetBlur(enabled bool, offset float32) error {
	if res := C.flange_post_set_blur(c.ptr, C.bool(enabled), C.float(offset)); res != C.FLANGE_OK {
		return fmt.Errorf("flange_post_set_blur falhou: %d", int(res))
	}
	return nil
}

func (c *Context) PostSetShaderSPV(spv []byte) error {
	if len(spv) == 0 || len(spv)%4 != 0 {
		return fmt.Errorf("flange: SPIR-V invalido (%d bytes)", len(spv))
	}
	res := C.flange_post_set_shader_spv(c.ptr, (*C.uint32_t)(unsafe.Pointer(&spv[0])), C.size_t(len(spv)))
	if res != C.FLANGE_OK {
		return fmt.Errorf("flange_post_set_shader_spv falhou: %d", int(res))
	}
	return nil
}

func (c *Context) PostAddShaderSPV(spv []byte) error {
	if len(spv) == 0 || len(spv)%4 != 0 {
		return fmt.Errorf("flange: SPIR-V invalido (%d bytes)", len(spv))
	}
	res := C.flange_post_add_shader_spv(c.ptr, (*C.uint32_t)(unsafe.Pointer(&spv[0])), C.size_t(len(spv)))
	if res != C.FLANGE_OK {
		return fmt.Errorf("flange_post_add_shader_spv falhou: %d", int(res))
	}
	return nil
}

func (c *Context) PostSetShadersSPV(spvs [][]byte) error {
	if len(spvs) == 0 {
		c.PostClearShader()
		return nil
	}
	if err := c.PostSetShaderSPV(spvs[0]); err != nil {
		return err
	}
	for i := 1; i < len(spvs); i++ {
		if err := c.PostAddShaderSPV(spvs[i]); err != nil {
			return err
		}
	}
	return nil
}

func (c *Context) PostPassCount() uint32 {
	return uint32(C.flange_post_pass_count(c.ptr))
}

type PostUniforms struct {
	Opacity      float32
	PasswordMode float32
	CursorTime   float32
	Cursor       [4]float32
	PrevCursor   [4]float32
	Mouse        [4]float32
	AreaBounds   Rect
}

func (c *Context) PostSetUniforms(u PostUniforms) error {
	cu := C.FlangePostUniforms{
		opacity:       C.float(u.Opacity),
		password_mode: C.float(u.PasswordMode),
		cursor_time:   C.float(u.CursorTime),
		cursor:        [4]C.float{C.float(u.Cursor[0]), C.float(u.Cursor[1]), C.float(u.Cursor[2]), C.float(u.Cursor[3])},
		prev_cursor:   [4]C.float{C.float(u.PrevCursor[0]), C.float(u.PrevCursor[1]), C.float(u.PrevCursor[2]), C.float(u.PrevCursor[3])},
		mouse:         [4]C.float{C.float(u.Mouse[0]), C.float(u.Mouse[1]), C.float(u.Mouse[2]), C.float(u.Mouse[3])},
		area_bounds:   C.FlangeRect{x: C.float(u.AreaBounds.X), y: C.float(u.AreaBounds.Y), w: C.float(u.AreaBounds.W), h: C.float(u.AreaBounds.H)},
	}
	if res := C.flange_post_set_uniforms(c.ptr, &cu); res != C.FLANGE_OK {
		return fmt.Errorf("flange_post_set_uniforms falhou: %d", int(res))
	}
	return nil
}

func (c *Context) PostClearShader() {
	C.flange_post_clear_shader(c.ptr)
}

func (c *Context) CreatePostEffectSPV(spv []byte) (Handle, error) {
	if len(spv) == 0 || len(spv)%4 != 0 {
		return Handle{}, fmt.Errorf("flange: SPIR-V invalido (%d bytes)", len(spv))
	}
	var ch C.FlangeHandle
	res := C.flange_post_effect_create_spv(c.ptr, (*C.uint32_t)(unsafe.Pointer(&spv[0])), C.size_t(len(spv)), &ch)
	if res != C.FLANGE_OK {
		return Handle{}, fmt.Errorf("flange_post_effect_create_spv falhou: %d", int(res))
	}
	return Handle{Index: uint32(ch.index), Generation: uint32(ch.generation)}, nil
}

func (c *Context) AddPostEffectPassSPV(effect Handle, spv []byte) error {
	if len(spv) == 0 || len(spv)%4 != 0 {
		return fmt.Errorf("flange: SPIR-V invalido (%d bytes)", len(spv))
	}
	ch := C.FlangeHandle{index: C.uint32_t(effect.Index), generation: C.uint32_t(effect.Generation)}
	res := C.flange_post_effect_add_pass_spv(c.ptr, ch, (*C.uint32_t)(unsafe.Pointer(&spv[0])), C.size_t(len(spv)))
	if res != C.FLANGE_OK {
		return fmt.Errorf("flange_post_effect_add_pass_spv falhou: %d", int(res))
	}
	return nil
}

func (c *Context) CreatePostEffectFile(path string) (Handle, error) {
	cp := C.CString(path)
	defer C.free(unsafe.Pointer(cp))
	var ch C.FlangeHandle
	res := C.flange_post_effect_create_file(c.ptr, cp, &ch)
	if res != C.FLANGE_OK {
		return Handle{}, fmt.Errorf("flange_post_effect_create_file falhou: %d", int(res))
	}
	return Handle{Index: uint32(ch.index), Generation: uint32(ch.generation)}, nil
}

func (c *Context) DestroyPostEffect(effect Handle) {
	ch := C.FlangeHandle{index: C.uint32_t(effect.Index), generation: C.uint32_t(effect.Generation)}
	C.flange_post_effect_destroy(c.ptr, ch)
}

func (c *Context) SetCSDHitTest(titlebarH, resizeBorder, excludeLeft, excludeRight int) bool {
	return bool(C.flange_window_set_csd_hit_test(
		c.ptr,
		C.int32_t(titlebarH),
		C.int32_t(resizeBorder),
		C.int32_t(excludeLeft),
		C.int32_t(excludeRight),
	))
}

func (c *Context) ClearCSDHitTest() bool {
	return bool(C.flange_window_set_csd_hit_test(c.ptr, 0, 0, 0, 0))
}

func (c *Context) ImageCreate(width, height uint32, rgba []byte) (Handle, error) {
	if width == 0 || height == 0 || uint64(len(rgba)) < uint64(width)*uint64(height)*4 {
		return Handle{}, fmt.Errorf("flange: buffer RGBA invalido (%d bytes para %dx%d)", len(rgba), width, height)
	}
	var ch C.FlangeHandle
	res := C.flange_image_create(c.ptr, C.uint32_t(width), C.uint32_t(height), unsafe.Pointer(&rgba[0]), &ch)
	if res != C.FLANGE_OK {
		return Handle{}, fmt.Errorf("flange_image_create falhou: %d", int(res))
	}
	return Handle{Index: uint32(ch.index), Generation: uint32(ch.generation)}, nil
}

func (c *Context) ImageUpdate(h Handle, rgba []byte) error {
	if len(rgba) == 0 {
		return fmt.Errorf("flange: buffer RGBA vazio para ImageUpdate")
	}
	ch := C.FlangeHandle{index: C.uint32_t(h.Index), generation: C.uint32_t(h.Generation)}
	res := C.flange_image_update(c.ptr, ch, 0, 0, unsafe.Pointer(&rgba[0]))
	if res != C.FLANGE_OK {
		return fmt.Errorf("flange_image_update falhou: %d", int(res))
	}
	return nil
}

func (c *Context) ImageUpdateSized(h Handle, width, height uint32, rgba []byte) error {
	if width == 0 || height == 0 || uint64(len(rgba)) < uint64(width)*uint64(height)*4 {
		return fmt.Errorf("flange: buffer RGBA invalido (%d bytes para %dx%d)", len(rgba), width, height)
	}
	ch := C.FlangeHandle{index: C.uint32_t(h.Index), generation: C.uint32_t(h.Generation)}
	res := C.flange_image_update(c.ptr, ch, C.uint32_t(width), C.uint32_t(height), unsafe.Pointer(&rgba[0]))
	if res != C.FLANGE_OK {
		return fmt.Errorf("flange_image_update falhou: %d", int(res))
	}
	return nil
}

func (c *Context) ImageDestroy(h Handle) {
	C.flange_image_destroy(c.ptr, C.FlangeHandle{index: C.uint32_t(h.Index), generation: C.uint32_t(h.Generation)})
}

func SVGRasterize(svg []byte, width, height uint32) ([]byte, error) {
	if len(svg) == 0 || width == 0 || height == 0 {
		return nil, fmt.Errorf("flange: SVG ou dimensoes invalidas")
	}
	rgba := make([]byte, uint64(width)*uint64(height)*4)
	res := C.flange_svg_rasterize(
		(*C.uint8_t)(unsafe.Pointer(&svg[0])), C.size_t(len(svg)),
		C.uint32_t(width), C.uint32_t(height),
		(*C.uint8_t)(unsafe.Pointer(&rgba[0])), C.size_t(len(rgba)),
	)
	if res != C.FLANGE_OK {
		return nil, fmt.Errorf("flange_svg_rasterize falhou: %d", int(res))
	}
	return rgba, nil
}

func (c *Context) ImageCreateSVG(svg []byte, logicalW, logicalH uint32, displayScale float32) (Handle, error) {
	if len(svg) == 0 || logicalW == 0 || logicalH == 0 {
		return Handle{}, fmt.Errorf("flange: SVG ou dimensoes invalidas")
	}
	var ch C.FlangeHandle
	res := C.flange_image_create_svg(
		c.ptr, (*C.uint8_t)(unsafe.Pointer(&svg[0])), C.size_t(len(svg)),
		C.uint32_t(logicalW), C.uint32_t(logicalH), C.float(displayScale), &ch,
	)
	if res != C.FLANGE_OK {
		return Handle{}, fmt.Errorf("flange_image_create_svg falhou: %d", int(res))
	}
	return Handle{Index: uint32(ch.index), Generation: uint32(ch.generation)}, nil
}

func (c *Context) ImageCreateSVGFile(path string, logicalW, logicalH uint32, displayScale float32) (Handle, error) {
	cp := C.CString(path)
	defer C.free(unsafe.Pointer(cp))
	var ch C.FlangeHandle
	res := C.flange_image_create_svg_file(
		c.ptr, cp, C.uint32_t(logicalW), C.uint32_t(logicalH), C.float(displayScale), &ch,
	)
	if res != C.FLANGE_OK {
		return Handle{}, fmt.Errorf("flange_image_create_svg_file falhou: %d", int(res))
	}
	return Handle{Index: uint32(ch.index), Generation: uint32(ch.generation)}, nil
}
