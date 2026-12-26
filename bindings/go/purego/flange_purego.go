// Package purego defines a CGO-free Go ABI layer for libflange.so.
//
// This package has zero external dependencies and compiles without a C compiler
// (CGO_ENABLED=0). It mirrors the 16-byte-aligned POD layouts and constants of
// include/flange.h and include/flange_events.h so Go applications can bind
// libflange.so dynamically at runtime using github.com/ebitengine/purego
// (or any equivalent dlopen wrapper).
//
// Example binding with github.com/ebitengine/purego:
//
//	lib, err := purego.Dlopen("libflange.so", purego.RTLD_NOW|purego.RTLD_GLOBAL)
//	var abiVersion func() uint32
//	purego.RegisterLibFunc(&abiVersion, lib, "flange_abi_version")
package purego

import (
	"errors"
	"fmt"
	"unsafe"
)

// Core version & ABI constants matching include/flange.h and include/flange_module.h.
const (
	VersionMajor     uint32 = 0
	VersionMinor     uint32 = 1
	ABIVersion       uint32 = 1
	ModuleABIVersion uint32 = 1
)

// Result mirrors FlangeResult from include/flange.h.
type Result int32

const (
	OK              Result = 0
	ErrInvalidArg   Result = -1
	ErrOutOfMemory  Result = -2
	ErrPlatformInit Result = -3
	ErrVulkanInit   Result = -4
)

func (r Result) Error() string {
	switch r {
	case OK:
		return "flange: OK"
	case ErrInvalidArg:
		return "flange: invalid argument"
	case ErrOutOfMemory:
		return "flange: out of memory"
	case ErrPlatformInit:
		return "flange: platform init failed"
	case ErrVulkanInit:
		return "flange: vulkan init failed"
	default:
		return fmt.Sprintf("flange: unknown error (%d)", int32(r))
	}
}

// Quad flags matching FLANGE_QUAD_FLAG_* in include/flange.h.
const (
	QuadFlagShadow    uint32 = 1 << 0
	QuadFlagGradient  uint32 = 1 << 1
	QuadFlagUndercurl uint32 = 1 << 2
	QuadFlagArc       uint32 = 1 << 3
)

// LogLevel mirrors FlangeLogLevel.
type LogLevel int32

const (
	LogDebug LogLevel = 0
	LogInfo  LogLevel = 1
	LogWarn  LogLevel = 2
	LogError LogLevel = 3
)

// HitTestResult mirrors FlangeHitTestResult for Client-Side Decorations.
type HitTestResult int32

const (
	HitNormal            HitTestResult = 0
	HitDraggable         HitTestResult = 1
	HitResizeTopLeft     HitTestResult = 2
	HitResizeTop         HitTestResult = 3
	HitResizeTopRight    HitTestResult = 4
	HitResizeRight       HitTestResult = 5
	HitResizeBottomRight HitTestResult = 6
	HitResizeBottom      HitTestResult = 7
	HitResizeBottomLeft  HitTestResult = 8
	HitResizeLeft        HitTestResult = 9
)

// Handle mirrors FlangeHandle (8 bytes, generational slot handle).
type Handle struct {
	Index      uint32
	Generation uint32
}

// Rect mirrors FlangeRect (16 bytes).
type Rect struct {
	X, Y, W, H float32
}

// Color mirrors FlangeColor (16 bytes, sRGB in [0, 1], straight alpha on input).
type Color struct {
	R, G, B, A float32
}

// ColorFromHex converts an 0xRRGGBBAA hex value into an sRGB Color in [0, 1].
func ColorFromHex(rgba uint32) Color {
	return Color{
		R: float32((rgba>>24)&0xFF) / 255.0,
		G: float32((rgba>>16)&0xFF) / 255.0,
		B: float32((rgba>>8)&0xFF) / 255.0,
		A: float32(rgba&0xFF) / 255.0,
	}
}

// ColorFromRGBHex converts an 0xRRGGBB hex value into an opaque sRGB Color.
func ColorFromRGBHex(rgb uint32) Color {
	return ColorFromHex((rgb << 8) | 0xFF)
}

// Glyph mirrors FlangeGlyph (48 bytes).
type Glyph struct {
	Bounds Rect
	UV     Rect
	Color  Color
}

// Quad mirrors FlangeQuad (96 bytes).
type Quad struct {
	Bounds       Rect
	CornerRadii  [4]float32
	BorderWidths [4]float32
	BgColor      Color
	BorderColor  Color
	ClipID       uint32
	Flags        uint32
	_            [2]uint32 // explicit padding to 96 bytes
}

// DrawCmdKind mirrors FlangeDrawCmdKind.
type DrawCmdKind uint32

const (
	DrawCmdQuads  DrawCmdKind = 0
	DrawCmdGlyphs DrawCmdKind = 1
	DrawCmdImages DrawCmdKind = 2
)

// DrawCmd mirrors FlangeDrawCmd for Z-ordered rendering.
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

// GpuTimestamps mirrors FlangeGpuTimestamps.
type GpuTimestamps struct {
	QuadsUS  float64
	TextUS   float64
	ImagesUS float64
	PostUS   float64
	TotalUS  float64
	Valid    bool
	_        [7]byte
}

// FrameDesc mirrors FlangeFrameDesc (caller-owned arena slice).
type FrameDesc struct {
	Data        uintptr
	Size        uint32
	QuadOffset  uint32
	QuadCount   uint32
	GlyphOffset uint32
	GlyphCount  uint32
	ClipOffset  uint32
	ClipCount   uint32
}

// CheckABI verifies that all POD struct sizes match the C ABI contract.
func CheckABI() error {
	if got := unsafe.Sizeof(Handle{}); got != 8 {
		return fmt.Errorf("flange/purego: Handle size=%d, want 8", got)
	}
	if got := unsafe.Sizeof(Rect{}); got != 16 {
		return fmt.Errorf("flange/purego: Rect size=%d, want 16", got)
	}
	if got := unsafe.Sizeof(Color{}); got != 16 {
		return fmt.Errorf("flange/purego: Color size=%d, want 16", got)
	}
	if got := unsafe.Sizeof(Glyph{}); got != 48 {
		return fmt.Errorf("flange/purego: Glyph size=%d, want 48", got)
	}
	if got := unsafe.Sizeof(Quad{}); got != 96 {
		return fmt.Errorf("flange/purego: Quad size=%d, want 96", got)
	}
	return nil
}

// DefaultLibraryNames lists the standard shared library names searched on Linux.
func DefaultLibraryNames() []string {
	return []string{
		"libflange.so",
		"./build/libflange.so",
		"libflange.so.0",
	}
}

// Library represents a dynamically bound libflange.so handle.
// Callers using github.com/ebitengine/purego populate these function fields
// with purego.RegisterLibFunc after checking ABIVersion().
type Library struct {
	Path string

	ABIVersionFn       func() uint32
	RequestRedrawFn    func(ctx uintptr)
	TextHitTestFn      func(ctx uintptr, font Handle, utf8 string, targetX float32) uint32
	TextCursorXFn      func(ctx uintptr, font Handle, utf8 string, byteOffset uint32) float32
	SubmitFrameFn      func(ctx uintptr, frame *FrameDesc) Result
	WaitEventsFn       func(ctx uintptr) bool
	WakeFn             func(ctx uintptr)
	DestroyFn          func(ctx uintptr)
}

// Validate checks that the runtime library reports the expected ABI version.
func (l *Library) Validate() error {
	if l == nil || l.ABIVersionFn == nil {
		return errors.New("flange/purego: ABIVersionFn not bound")
	}
	if got := l.ABIVersionFn(); got != ABIVersion {
		return fmt.Errorf("flange/purego: ABI mismatch: lib=%d go=%d", got, ABIVersion)
	}
	return nil
}

func init() {
	if err := CheckABI(); err != nil {
		panic(err)
	}
}
