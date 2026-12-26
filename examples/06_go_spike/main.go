package main

import (
	"fmt"
	"os"
	"runtime"
	"unsafe"

	flange "flange/bindings/go"
)

func main() {
	/* SDL3/Wayland exige que criação da janela e WaitEvents fiquem na mesma OS thread */
	runtime.LockOSThread()
	defer runtime.UnlockOSThread()

	if err := flange.CheckABI(); err != nil {
		fmt.Fprintf(os.Stderr, "abi: %v\n", err)
		os.Exit(1)
	}

	ctx, err := flange.Create(flange.Config{
		Title:  fmt.Sprintf("Flange %d.%d - 06 Go CGO Spike", flange.VersionMajor, flange.VersionMinor),
		Width:  800,
		Height: 600,
	})
	if err != nil {
		fmt.Fprintf(os.Stderr, "erro: %v\n", err)
		os.Exit(1)
	}
	defer ctx.Destroy()

	/* Arena contígua em Go (alocada 1 única vez, zero ponteiros internos) */
	arena := make([]byte, 65536)
	quadOff := uint32(0)

	quads := []flange.Quad{
		{
			Bounds:       flange.Rect{X: 80, Y: 80, W: 640, H: 440},
			CornerRadii:  [4]float32{20, 20, 20, 20},
			BorderWidths: [4]float32{2, 2, 2, 2},
			BgColor:      flange.ColorFromRGBHex(0x1E2638),
			BorderColor:  flange.ColorFromRGBHex(0x475C85),
		},
		{
			Bounds:      flange.Rect{X: 130, Y: 360, W: 260, H: 56},
			CornerRadii: [4]float32{999, 999, 999, 999},
			BgColor:     flange.ColorFromRGBHex(0x00ADD8),
		},
	}

	quadBytes := unsafe.Slice((*byte)(unsafe.Pointer(&quads[0])), len(quads)*int(unsafe.Sizeof(flange.Quad{})))
	copy(arena[quadOff:], quadBytes)
	cursor := uint32(len(quadBytes))

	/* Alinha a 16 bytes antes dos glyphs */
	cursor = (cursor + 15) &^ 15
	glyphOff := cursor
	maxGlyphs := int(uint32(len(arena))-glyphOff) / int(unsafe.Sizeof(flange.Glyph{}))
	glyphs := unsafe.Slice((*flange.Glyph)(unsafe.Pointer(&arena[glyphOff])), maxGlyphs)

	white := flange.Color{R: 0.95, G: 0.97, B: 1.0, A: 1.0}
	muted := flange.Color{R: 0.72, G: 0.78, B: 0.88, A: 1.0}

	gcount := ctx.ShapeText("libflange rodando em Go via CGO!", 130, 210, white, glyphs)
	gcount += ctx.ShapeText("Arena []byte zero-copy, cgocheck=1 safe.", 130, 260, muted, glyphs[gcount:])
	gcount += ctx.ShapeText("Go + Vulkan 1.3", 172, 396, white, glyphs[gcount:])

	size := glyphOff + gcount*uint32(unsafe.Sizeof(flange.Glyph{}))

	if err := ctx.SubmitRaw(arena, size, quadOff, uint32(len(quads)), glyphOff, gcount); err != nil {
		fmt.Fprintf(os.Stderr, "submit: %v\n", err)
		os.Exit(1)
	}
	for ctx.WaitEvents() {
		if err := ctx.SubmitRaw(arena, size, quadOff, uint32(len(quads)), glyphOff, gcount); err != nil {
			fmt.Fprintf(os.Stderr, "submit: %v\n", err)
			os.Exit(1)
		}
	}
}
