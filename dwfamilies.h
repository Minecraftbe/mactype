#pragma once
#include <set>
#include <string>

// DirectWrite family names have no LOGFONT length limit or GDI charset.
namespace DWriteFamilies {
	using Rules = std::set<std::wstring>;

	inline const WCHAR* Lookup(const Rules& rules, const WCHAR* name)
	{
		if (!name || !*name)
			return nullptr;
		const size_t length = wcslen(name);
		for (const auto& rule : rules) {
			if (rule.size() > length + 1 && rule[length] == L'=' &&
				rule.find(L',') == std::wstring::npos &&
				!_wcsnicmp(rule.c_str(), name, length))
				return rule.c_str() + length + 1;
		}
		return nullptr;
	}

	inline bool& Resolving()
	{
		static thread_local bool active = false;
		return active;
	}

	struct Scope {
		Scope() { Resolving() = true; }
		~Scope() { Resolving() = false; }
	};

	inline const WCHAR* Replacement(const Rules& rules, const WCHAR* name)
	{
		if (Resolving())
			return nullptr;
		const WCHAR* target = Lookup(rules, name);
		if (!target || GetEnvironmentVariableW(L"MACTYPE_FONTSUBSTITUTES_ENV", nullptr, 0))
			return nullptr;
		return GetLastError() == ERROR_ENVVAR_NOT_FOUND ? target : nullptr;
	}

	template<class Find>
	HRESULT FindFamily(const Rules& rules, const WCHAR* name, UINT32* index, BOOL* exists, Find find)
	{
		const WCHAR* target = Replacement(rules, name);
		if (target && index && exists) {
			Scope scope;
			HRESULT hr = find(target, index, exists);
			if (SUCCEEDED(hr) && *exists)
				return hr;
		}
		return find(name, index, exists);
	}

	// CreateTextFormat can succeed with a missing family. Check the
	// caller's collection before changing the requested name.
	template<class Create>
	HRESULT CreateFormat(const Rules& rules, IDWriteFactory* factory, const WCHAR* name,
		IDWriteFontCollection* collection, IDWriteTextFormat** output, Create create)
	{
		const WCHAR* target = Replacement(rules, name);
		if (target && output) {
			Scope scope;
			IDWriteFontCollection* system = nullptr;
			if (!collection && SUCCEEDED(factory->GetSystemFontCollection(&system, FALSE)))
				collection = system;
			UINT32 index;
			BOOL exists = FALSE;
			bool found = collection && SUCCEEDED(collection->FindFamilyName(target, &index, &exists)) && exists;
			if (system)
				system->Release();
			if (found) {
				IDWriteTextFormat* result = nullptr;
				HRESULT hr = create(target, &result);
				if (SUCCEEDED(hr) && result) {
					*output = result;
					return hr;
				}
				if (result)
					result->Release();
			}
		}
		return create(name, output);
	}
}
