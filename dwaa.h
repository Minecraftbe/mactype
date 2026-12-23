#pragma once
#include <d2d1.h>
#include <dwrite_3.h>

namespace DWriteAA {
	// [General] DirectWriteAntiAliasMode, also available per process/group.
	// Omit or use -2 to keep the previous behavior. With DirectWrite=1 and
	// DirectWriteRender=0 only the selected AA and optional family rules apply.
	// -1..6 use MacType's AntiAliasMode numbering. Light filtering and
	// PenTile subpixel positions are FreeType features, not DirectWrite modes.
	enum Mode {
		Inherit = -2, Mono = -1, Gray = 0, Light = 1, RGBOrder = 2, BGROrder = 3,
		LightRGB = 4, LightBGR = 5, PenTile = 6, ClearType = 7, SystemDefault = 8
	};

	inline Mode Parse(const wchar_t* value)
	{
		if (!value || !*value)
			return Inherit;
		wchar_t* end;
		long mode = wcstol(value, &end, 10);
		if (end == value)
			return Inherit;
		while (*end == L' ' || *end == L'\t')
			++end;
		return !*end && mode >= Mono && mode <= SystemDefault
			? static_cast<Mode>(mode) : Inherit;
	}

	inline D2D1_TEXT_ANTIALIAS_MODE TextMode(Mode mode)
	{
		switch (mode) {
		case Mono: return D2D1_TEXT_ANTIALIAS_MODE_ALIASED;
		case Gray: case Light: case PenTile: return D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE;
		case RGBOrder: case BGROrder: case LightRGB: case LightBGR: case ClearType:
			return D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE;
		default: return D2D1_TEXT_ANTIALIAS_MODE_DEFAULT;
		}
	}

	inline DWRITE_PIXEL_GEOMETRY Geometry(Mode mode)
	{
		switch (mode) {
		case RGBOrder: case LightRGB: return DWRITE_PIXEL_GEOMETRY_RGB;
		case BGROrder: case LightBGR: return DWRITE_PIXEL_GEOMETRY_BGR;
		default: return DWRITE_PIXEL_GEOMETRY_FLAT; // No geometry override.
		}
	}

	inline DWRITE_RENDERING_MODE1 CompatibleRendering(Mode mode, DWRITE_RENDERING_MODE1 original)
	{
		if (mode == Inherit || mode == SystemDefault || original == DWRITE_RENDERING_MODE1_DEFAULT)
			return original;
		// Direct2D rejects mismatched aliased and antialiased settings at EndDraw.
		if (mode == Mono)
			return DWRITE_RENDERING_MODE1_ALIASED;
		return original == DWRITE_RENDERING_MODE1_ALIASED ? DWRITE_RENDERING_MODE1_DEFAULT : original;
	}

	// Return a new reference only when a change is necessary. Do not
	// downgrade application rendering parameters to an older interface.
	inline IDWriteRenderingParams3* WithAntialias(Mode mode, IDWriteFactory3* factory,
		IDWriteRenderingParams3* source)
	{
		if (!source || !factory)
			return nullptr;
		auto geometry = Geometry(mode);
		if (geometry == DWRITE_PIXEL_GEOMETRY_FLAT)
			geometry = source->GetPixelGeometry();
		auto rendering = CompatibleRendering(mode, source->GetRenderingMode1());
		if (geometry == source->GetPixelGeometry() && rendering == source->GetRenderingMode1())
			return nullptr;
		IDWriteRenderingParams3* result = nullptr;
		if (FAILED(factory->CreateCustomRenderingParams(source->GetGamma(),
			source->GetEnhancedContrast(), source->GetGrayscaleEnhancedContrast(),
			source->GetClearTypeLevel(), geometry, rendering,
			source->GetGridFitMode(), &result)))
			return nullptr;
		return result;
	}

	// Raw analysis clients choose their texture layout before calling us.
	// Keep their bounds and byte count, including for 3-channel gray masks.
	inline bool AdjustMask(Mode mode)
	{
		return mode == Mono || TextMode(mode) == D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE;
	}

	inline void ApplyMask(Mode mode, DWRITE_TEXTURE_TYPE type, const RECT* bounds,
		BYTE* data, UINT32 size)
	{
		if (!AdjustMask(mode) || !data || !bounds ||
			bounds->right <= bounds->left || bounds->bottom <= bounds->top)
			return;
		const UINT64 width = UINT64(INT64(bounds->right) - bounds->left);
		const UINT64 height = UINT64(INT64(bounds->bottom) - bounds->top);
		const UINT64 count = width * height;
		if (type == DWRITE_TEXTURE_CLEARTYPE_3x1 && count <= size / 3) {
			for (UINT64 i = 0; i < count; ++i, data += 3) {
				BYTE alpha = BYTE((data[0] + data[1] + data[2] + 1) / 3);
				if (mode == Mono)
					alpha = alpha >= 128 ? 255 : 0;
				data[0] = data[1] = data[2] = alpha;
			}
		} else if (mode == Mono && type == DWRITE_TEXTURE_ALIASED_1x1 && count <= size) {
			for (UINT64 i = 0; i < count; ++i)
				data[i] = data[i] >= 128 ? 255 : 0;
		}
	}
}
