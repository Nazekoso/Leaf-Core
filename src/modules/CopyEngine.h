#pragma once
#include "../core/Common.h"
#include <map>

// Copies of what Leaf Core takes out of Windows (startup entries, entries of the installed list), one
// text file of key=value lines each, and the "reviewed" marks of the warnings. Shared by StartupEngine
// and AppsEngine.
namespace Copies {

std::string Hex(const void* p, size_t n);
std::string Hex(const std::wstring& s);
bool Unhex(const std::string& s, std::vector<BYTE>& out);
std::wstring Wide(const std::vector<BYTE>& b);
using Fields = std::map<std::string, std::string>;
bool ReadFields(const std::string& text, Fields& out);   // false when a line is not key=value or the last one is cut

std::wstring Dir(const wchar_t* sub);                    // the folder of one kind of copy, inside Leaf Core's
bool ReadAll(HANDLE h, std::vector<BYTE>& out);          // up to 8 MB
// Writes a new file <date>-<time>-<n><ext> and reads it back. admin: only an administrator may have
// written it, because it will be put back with those rights.
DWORD Save(const wchar_t* sub, const wchar_t* ext, const std::string& text, bool admin, std::wstring& file);
// trusted: false when somebody without administrator rights could have written it.
DWORD Load(const std::wstring& file, std::string& text, bool& trusted);
std::vector<std::wstring> List(const wchar_t* sub, const wchar_t* ext);   // newest first
std::wstring Now();                                      // "2026-12-22 13:05"

// The warnings marked as reviewed: hashes of what the user saw, in one settings.ini key.
std::wstring Mark(const std::wstring& what);
bool Marked(const wchar_t* key, const std::wstring& what);
bool SetMarked(const wchar_t* key, const std::wstring& what, bool on);

bool Security(const std::wstring& text);                 // names a security product (name, command and publisher together)

}
