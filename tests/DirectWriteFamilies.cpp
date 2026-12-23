#include <windows.h>
#include <dwrite.h>
#include <d2d1.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <vector>
#include <cstdio>
#include "../dwfamilies.h"

using Microsoft::WRL::ComPtr;
using DWriteFamilies::Rules;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "Failed line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
#define OK(x) do { HRESULT hr = (x); if (FAILED(hr)) fprintf(stderr, "HRESULT %08lx\n", hr); CHECK(SUCCEEDED(hr)); } while (0)

int main(int argc, char** argv)
{
	const bool integration = argc == 2 && !strcmp(argv[1], "--core");
	CHECK(argc == 1 || integration);
	if (GetModuleHandleW(L"MacType64.Core.dll") || GetModuleHandleW(L"MacType.Core.dll")) {
		fprintf(stderr, "Existing MacType Core detected. Baseline is not isolated.\n");
		CHECK(!integration);
	}
	OK(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
	ComPtr<IDWriteFactory> dw;
	OK(DWriteCreateFactory(DWRITE_FACTORY_TYPE_ISOLATED, __uuidof(IDWriteFactory),
		reinterpret_cast<IUnknown**>(dw.GetAddressOf())));
	ComPtr<IDWriteFontCollection> fonts;
	OK(dw->GetSystemFontCollection(&fonts));
	ComPtr<IWICImagingFactory> wic;
	OK(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)));
	ComPtr<ID2D1Factory> d2d;
	OK(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d.GetAddressOf()));
	ComPtr<IDWriteRenderingParams> params;
	OK(dw->CreateCustomRenderingParams(1.8f, 0.5f, 0.8f, DWRITE_PIXEL_GEOMETRY_RGB,
		DWRITE_RENDERING_MODE_NATURAL, &params));

	const WCHAR* source = L"Microsoft YaHei";
	const WCHAR* target = L"Noto Sans SC";
	Rules rules = { L"Microsoft YaHei=Noto Sans SC", L"Microsoft YaHei UI=Noto Sans SC",
		L"微软雅黑=Noto Sans SC", L"微软雅黑 UI=Noto Sans SC" };
	auto find = [&](const WCHAR* name, UINT32* index, BOOL* exists) {
		return fonts->FindFamilyName(name, index, exists);
	};
	UINT32 expected, original, actual;
	BOOL exists;
	OK(find(target, &expected, &exists));
	CHECK(exists);
	OK(find(source, &original, &exists));
	CHECK(exists && original != expected);
	for (auto name : { L"microsoft yahei", L"Microsoft YaHei UI", L"微软雅黑", L"微软雅黑 UI" }) {
		OK(DWriteFamilies::FindFamily(rules, name, &actual, &exists, find));
		CHECK(exists && actual == expected);
	}
	Rules missing = { L"Microsoft YaHei=MissingFamily_73821" };
	OK(DWriteFamilies::FindFamily(missing, source, &actual, &exists, find));
	CHECK(exists && actual == original);
	// A failed replacement must retry the original. Nested calls must not
	// follow another rule while the target is being resolved.
	int attempts = 0;
	IDWriteTextFormat* fallback = nullptr;
	OK(DWriteFamilies::CreateFormat(rules, dw.Get(), source, fonts.Get(), &fallback,
		[&](const WCHAR* name, IDWriteTextFormat** out) -> HRESULT {
			if (++attempts == 1) {
				CHECK(!wcscmp(name, target) && !DWriteFamilies::Replacement(rules, source));
				return E_FAIL;
			}
			CHECK(!wcscmp(name, source));
			return dw->CreateTextFormat(name, nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
				DWRITE_FONT_STRETCH_NORMAL, 18, L"zh-CN", out);
		}));
	CHECK(attempts == 2 && fallback);
	fallback->Release();
	const WCHAR text[] = L"中文混排 Windows 11 123 — ☀ Ω 😀";
	const UINT width = 520, height = 60;
	std::vector<BYTE> baseline[2];
	auto compare = [&](bool loaded) {
		for (auto weight : { DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_WEIGHT_BOLD }) {
			ComPtr<IDWriteFontFamily> family;
			ComPtr<IDWriteFont> matched;
			ComPtr<IDWriteFontFace> face;
			OK(fonts->GetFontFamily(expected, &family));
			OK(family->GetFirstMatchingFont(weight, DWRITE_FONT_STRETCH_NORMAL,
				DWRITE_FONT_STYLE_NORMAL, &matched));
			CHECK(matched->GetWeight() == weight);
			OK(matched->CreateFontFace(&face));
			ComPtr<IDWriteFont> resolved;
			OK(fonts->GetFontFromFontFace(face.Get(), &resolved));
			CHECK(resolved->GetWeight() == weight);
			ComPtr<IDWriteFontFamily> resolvedFamily;
			ComPtr<IDWriteLocalizedStrings> names;
			OK(resolved->GetFontFamily(&resolvedFamily));
			OK(resolvedFamily->GetFamilyNames(&names));
			bool found = false;
			for (UINT32 i = 0; i < names->GetCount(); ++i) {
				WCHAR value[128];
				OK(names->GetString(i, value, ARRAYSIZE(value)));
				if (!_wcsicmp(value, target))
					found = true;
			}
			CHECK(found);
			auto render = [&](const WCHAR* name, const Rules* mapping, const WCHAR* want) {
				ComPtr<IDWriteTextFormat> format;
				auto create = [&](const WCHAR* family, IDWriteTextFormat** out) {
					return dw->CreateTextFormat(family, nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
						DWRITE_FONT_STRETCH_NORMAL, 18, L"zh-CN", out);
				};
				if (mapping)
					OK(DWriteFamilies::CreateFormat(*mapping, dw.Get(), name, nullptr, &format, create));
				else
					OK(create(name, &format));
				WCHAR selected[128];
				OK(format->GetFontFamilyName(selected, 128));
				CHECK(!_wcsicmp(selected, want) && format->GetFontWeight() == weight);
				ComPtr<IWICBitmap> bitmap;
				OK(wic->CreateBitmap(width, height, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bitmap));
				ComPtr<ID2D1RenderTarget> rt;
				OK(d2d->CreateWicBitmapRenderTarget(bitmap.Get(),
					D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
						D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96), &rt));
				ComPtr<ID2D1SolidColorBrush> brush;
				OK(rt->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::Black), &brush));
				rt->SetTextRenderingParams(params.Get());
				ComPtr<IDWriteRenderingParams> used;
				rt->GetTextRenderingParams(&used);
				CHECK(used && used->GetGamma() == 1.8f && used->GetEnhancedContrast() == 0.5f &&
					used->GetClearTypeLevel() == 0.8f && used->GetPixelGeometry() == DWRITE_PIXEL_GEOMETRY_RGB &&
					used->GetRenderingMode() == DWRITE_RENDERING_MODE_NATURAL);
				rt->BeginDraw();
				rt->Clear(D2D1::ColorF(D2D1::ColorF::White));
				rt->DrawText(text, ARRAYSIZE(text)-1, format.Get(), D2D1::RectF(4, 4, float(width), float(height)), brush.Get());
				OK(rt->EndDraw());
				std::vector<BYTE> pixels(width * height * 4);
				OK(bitmap->CopyPixels(nullptr, width * 4, UINT(pixels.size()), pixels.data()));
				return pixels;
			};
			auto& native = baseline[weight == DWRITE_FONT_WEIGHT_BOLD];
			if (loaded) {
				CHECK(native == render(source, nullptr, target));
				printf("core: weight %d matches native target\n", weight);
				continue;
			}
			Rules empty;
			auto a = render(source, nullptr, source);
			auto b = render(target, nullptr, target);
			auto c = render(source, &rules, target);
			CHECK(a != b && b == c);
			native = b;
			CHECK(a == render(source, &empty, source));
			CHECK(a == render(source, &missing, source));
			printf("weight %d: A != B, B/C identical, empty/missing match A\n", weight);
		}
	};
	compare(false);
	if (integration) {
		// Explicit opt-in, only load the test copy beside this executable.
		WCHAR path[MAX_PATH];
		DWORD length = GetModuleFileNameW(nullptr, path, MAX_PATH);
		CHECK(length && length < MAX_PATH);
		std::wstring dir(path);
		dir.resize(dir.find_last_of(L'\\') + 1);
		CHECK(GetFileAttributesW((dir + L"MacType.ini").c_str()) != INVALID_FILE_ATTRIBUTES);
		auto core = dir + (sizeof(void*) == 8 ? L"MacType64.Core.dll" : L"MacType.Core.dll");
		CHECK(LoadLibraryExW(core.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32));
		dw.Reset();
		fonts.Reset();
		OK(DWriteCreateFactory(DWRITE_FACTORY_TYPE_ISOLATED, __uuidof(IDWriteFactory),
			reinterpret_cast<IUnknown**>(dw.GetAddressOf())));
		OK(dw->GetSystemFontCollection(&fonts));
		OK(find(source, &actual, &exists));
		CHECK(exists && actual == expected);
		compare(true);
	}
}
