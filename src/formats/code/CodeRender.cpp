// SPDX-License-Identifier: MIT
// CodeRender.cpp: ShellThumbs thumbnail and preview renderer for code formats.
#include "CodeRender.h"
#include <vector>
#include <string>
#include <string_view>
#include <algorithm>
#include <unordered_set>
#include <shlwapi.h>
#include <dwmapi.h>
#include <uxtheme.h>
#include <cmath>

#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "uxtheme.lib")

namespace ShellThumbs {

namespace {

// ─────────────────────────────────────────────────────────────────────────────
// Language Classifications (Matched with TextMate Grammars)
// ─────────────────────────────────────────────────────────────────────────────
enum class CodeLang {
    Cpp,        // C, C++, C3, CUDA, Objective-C/C++
    CSharp,     // C#, Cake
    Java,       // Java, Kotlin, Scala, Groovy, Dart, Apex
    Python,     // Python, Mojo, Coconut
    JavaScript, // JavaScript, JSX, Vue, Svelte, Astro, ActionScript
    TypeScript, // TypeScript, TSX
    Rust,       // Rust, Ron
    Go,         // Go
    HtmlXml,    // HTML, XML, XAML, SVG, Blade, Twig, Plist, XSL
    Css,        // CSS, SCSS, SASS, LESS, Stylus
    Json,       // JSON, JSONC, JSON5, JSONL, GeoJSON
    Yaml,       // YAML
    TomlIni,    // TOML, INI, CFG, CONF, ENV, Properties, Systemd
    Sql,        // SQL, CQL, PL/SQL, PG-SQL, SQLite, Kusto, PRQL
    Markdown,   // Markdown, MDX, AsciiDoc, RST
    PowerShell, // PowerShell (ps1, psm1, psd1)
    Batch,      // Windows Batch (bat, cmd)
    Shell,      // Bash, Zsh, Sh, Fish, Ksh
    CMake,      // CMakeLists.txt, .cmake
    Docker,     // Dockerfile, Containerfile
    Php,        // PHP
    Ruby,       // Ruby, Rake, Gemspec, ERB
    Lua,        // Lua, Luau
    Swift,      // Swift
    Zig,        // Zig, Zon
    Assembly,   // x86/x64/ARM Assembly (asm, nasm, s)
    Shader,     // HLSL, GLSL, WGSL, ShaderLab
    Latex,      // LaTeX, TeX, BibTeX
    Diff,       // Git Diff / Patch
    Solidity,   // Solidity, Vyper, Cairo
    GraphQL,    // GraphQL
    Lisp,       // Lisp, Clojure, Scheme, Racket
    Haskell,    // Haskell, PureScript, Cabal
    Erlang,     // Erlang, Elixir
    Fortran,    // Fortran
    Pascal,     // Pascal, Delphi
    Ada,        // Ada
    VHDL,       // VHDL
    Verilog,    // Verilog, SystemVerilog
    R,          // R
    Perl,       // Perl
    Generic     // Universal safe fallback
};

// ─────────────────────────────────────────────────────────────────────────────
// TextMate Scope Classifications (Direct Match with VS Code Dark+ / Light+)
// ─────────────────────────────────────────────────────────────────────────────
enum class Scope {
    Default,
    Comment,            // comment (line & block)
    DocComment,         // comment.block.documentation (docstrings, Javadoc)
    String,             // string.quoted
    StringEscape,       // constant.character.escape
    StringRegex,        // string.regexp
    ConstantNumeric,    // constant.numeric
    ConstantLanguage,   // constant.language (true, false, null, nullptr, None, nil)
    Keyword,            // keyword (class, struct, fn, def, var, const, let)
    KeywordControl,     // keyword.control (if, else, for, while, return, try, match)
    KeywordOperator,    // keyword.operator (+, -, *, =, ==, !=, =>, ->)
    StorageType,        // storage.type (int, void, bool, auto, float, double)
    EntityNameType,     // entity.name.type, support.type (Class names, structs)
    EntityNameFunction, // entity.name.function, support.function (functions, macros)
    EntityNameTag,      // entity.name.tag (<html>, <div>, <Application>, <Grid>)
    PunctuationTag,     // punctuation.definition.tag (<, >, </, />)
    EntityAttribute,    // entity.other.attribute-name (class, id, xmlns, -Param)
    VariableProperty,   // variable.other.property, support.type.property-name ("key":)
    Variable,           // variable ($var, %VAR%, this, self)
    Preprocessor,       // meta.preprocessor (#include, #define, #pragma, #ifdef)
    MarkdownHeader,     // markup.heading (# Heading)
    MarkdownCode,       // markup.inline.raw (`code`)
    MarkdownLink,       // markup.underline.link ([text](url))
    BracketGold,        // punctuation.bracket (depth % 3 == 0)
    BracketOrchid,      // punctuation.bracket (depth % 3 == 1)
    BracketSkyBlue      // punctuation.bracket (depth % 3 == 2)
};

struct TokenRun {
    int startCol{0};
    int length{0};
    Scope scope{Scope::Default};
};

// ─────────────────────────────────────────────────────────────────────────────
// Multiline Lexer State (Thread-safe line-by-line block continuity)
// ─────────────────────────────────────────────────────────────────────────────
enum class BlockState : uint8_t {
    None = 0,
    CommentC,           // /* ... */
    CommentHtml,        // <!-- ... -->
    CommentPowerShell,  // <# ... #>
    CommentLua,         // --[[ ... ]]
    CommentHaskell,     // {- ... -}
    CommentPascal,      // (* ... *)
    StringTripleDouble, // """ ... """ (Python, C#)
    StringTripleSingle, // ''' ... ''' (Python)
    StringBacktick,     // ` ... ` (JS/TS, Go)
    StringRawCpp        // R"( ... )"
};

struct LineLexState {
    BlockState block{BlockState::None};
    int bracketDepth{0};
    bool inXmlTag{false}; // Multiline XML/HTML tag context
};

// ─────────────────────────────────────────────────────────────────────────────
// Extension Detection: Matches all 260 tm-grammars and 635 ShellThumbs extensions
// ─────────────────────────────────────────────────────────────────────────────
static CodeLang DetectLanguage(const wchar_t* path) {
    if (!path) return CodeLang::Generic;

    // Check special filenames
    const wchar_t* fname = wcsrchr(path, L'\\');
    if (!fname) fname = wcsrchr(path, L'/');
    fname = fname ? fname + 1 : path;

    if (_wcsicmp(fname, L"CMakeLists.txt") == 0) return CodeLang::CMake;
    if (_wcsicmp(fname, L"Dockerfile") == 0 || _wcsicmp(fname, L"Containerfile") == 0) return CodeLang::Docker;
    if (_wcsicmp(fname, L"Makefile") == 0 || _wcsicmp(fname, L"GNUmakefile") == 0) return CodeLang::Shell;
    if (_wcsicmp(fname, L".gitignore") == 0 || _wcsicmp(fname, L".gitconfig") == 0 ||
        _wcsicmp(fname, L".editorconfig") == 0 || _wcsicmp(fname, L".env") == 0)
        return CodeLang::TomlIni;

    const wchar_t* ext = wcsrchr(path, L'.');
    if (!ext) return CodeLang::Generic;

    // C / C++
    if (_wcsicmp(ext, L".cpp") == 0 || _wcsicmp(ext, L".c") == 0 || _wcsicmp(ext, L".cc") == 0 ||
        _wcsicmp(ext, L".cxx") == 0 || _wcsicmp(ext, L".c++") == 0 || _wcsicmp(ext, L".h") == 0 ||
        _wcsicmp(ext, L".hpp") == 0 || _wcsicmp(ext, L".hxx") == 0 || _wcsicmp(ext, L".h++") == 0 ||
        _wcsicmp(ext, L".inl") == 0 || _wcsicmp(ext, L".ipp") == 0 || _wcsicmp(ext, L".cu") == 0 ||
        _wcsicmp(ext, L".cuh") == 0 || _wcsicmp(ext, L".m") == 0 || _wcsicmp(ext, L".mm") == 0 ||
        _wcsicmp(ext, L".c3") == 0 || _wcsicmp(ext, L".c3i") == 0 || _wcsicmp(ext, L".c3t") == 0 ||
        _wcsicmp(ext, L".rc") == 0 || _wcsicmp(ext, L".d") == 0 || _wcsicmp(ext, L".di") == 0)
        return CodeLang::Cpp;

    // C#
    if (_wcsicmp(ext, L".cs") == 0 || _wcsicmp(ext, L".csx") == 0 || _wcsicmp(ext, L".cake") == 0)
        return CodeLang::CSharp;

    // Java / JVM / Dart
    if (_wcsicmp(ext, L".java") == 0 || _wcsicmp(ext, L".jav") == 0 || _wcsicmp(ext, L".scala") == 0 ||
        _wcsicmp(ext, L".sc") == 0 || _wcsicmp(ext, L".groovy") == 0 || _wcsicmp(ext, L".gvy") == 0 ||
        _wcsicmp(ext, L".gradle") == 0 || _wcsicmp(ext, L".kt") == 0 || _wcsicmp(ext, L".kts") == 0 ||
        _wcsicmp(ext, L".ktm") == 0 || _wcsicmp(ext, L".dart") == 0 || _wcsicmp(ext, L".apex") == 0)
        return CodeLang::Java;

    // Python
    if (_wcsicmp(ext, L".py") == 0 || _wcsicmp(ext, L".pyw") == 0 || _wcsicmp(ext, L".pyi") == 0 ||
        _wcsicmp(ext, L".pyx") == 0 || _wcsicmp(ext, L".pxd") == 0 || _wcsicmp(ext, L".pxi") == 0 ||
        _wcsicmp(ext, L".rpy") == 0 || _wcsicmp(ext, L".cpy") == 0 || _wcsicmp(ext, L".gyp") == 0 ||
        _wcsicmp(ext, L".gypi") == 0 || _wcsicmp(ext, L".mojo") == 0)
        return CodeLang::Python;

    // JavaScript / JSX / Web
    if (_wcsicmp(ext, L".js") == 0 || _wcsicmp(ext, L".jsx") == 0 || _wcsicmp(ext, L".mjs") == 0 ||
        _wcsicmp(ext, L".cjs") == 0 || _wcsicmp(ext, L".es6") == 0 || _wcsicmp(ext, L".pac") == 0 ||
        _wcsicmp(ext, L".vue") == 0 || _wcsicmp(ext, L".svelte") == 0 || _wcsicmp(ext, L".astro") == 0 ||
        _wcsicmp(ext, L".as") == 0 || _wcsicmp(ext, L".actionscript") == 0 || _wcsicmp(ext, L".actionscript-3") == 0 ||
        _wcsicmp(ext, L".angular-expression") == 0)
        return CodeLang::JavaScript;

    // TypeScript / TSX
    if (_wcsicmp(ext, L".ts") == 0 || _wcsicmp(ext, L".tsx") == 0 || _wcsicmp(ext, L".mts") == 0 ||
        _wcsicmp(ext, L".cts") == 0 || _wcsicmp(ext, L".angular-ts") == 0)
        return CodeLang::TypeScript;

    // Rust
    if (_wcsicmp(ext, L".rs") == 0 || _wcsicmp(ext, L".ron") == 0 || _wcsicmp(ext, L".ara") == 0) return CodeLang::Rust;

    // Go
    if (_wcsicmp(ext, L".go") == 0) return CodeLang::Go;

    // HTML / XML / XAML / SVG
    if (_wcsicmp(ext, L".html") == 0 || _wcsicmp(ext, L".htm") == 0 || _wcsicmp(ext, L".xhtml") == 0 ||
        _wcsicmp(ext, L".shtml") == 0 || _wcsicmp(ext, L".xml") == 0 || _wcsicmp(ext, L".xaml") == 0 ||
        _wcsicmp(ext, L".axaml") == 0 || _wcsicmp(ext, L".svg") == 0 || _wcsicmp(ext, L".plist") == 0 ||
        _wcsicmp(ext, L".xsl") == 0 || _wcsicmp(ext, L".xslt") == 0 || _wcsicmp(ext, L".xsd") == 0 ||
        _wcsicmp(ext, L".dtd") == 0 || _wcsicmp(ext, L".rss") == 0 || _wcsicmp(ext, L".atom") == 0 ||
        _wcsicmp(ext, L".pom") == 0 || _wcsicmp(ext, L".wsdl") == 0 || _wcsicmp(ext, L".csproj") == 0 ||
        _wcsicmp(ext, L".vcxproj") == 0 || _wcsicmp(ext, L".props") == 0 || _wcsicmp(ext, L".targets") == 0 ||
        _wcsicmp(ext, L".manifest") == 0 || _wcsicmp(ext, L".resw") == 0 || _wcsicmp(ext, L".resx") == 0 ||
        _wcsicmp(ext, L".build.xml") == 0 || _wcsicmp(ext, L".config") == 0 || _wcsicmp(ext, L".wxi") == 0 ||
        _wcsicmp(ext, L".wxs") == 0 || _wcsicmp(ext, L".xul") == 0 || _wcsicmp(ext, L".xproc") == 0 ||
        _wcsicmp(ext, L".xquery") == 0 || _wcsicmp(ext, L".blade") == 0 || _wcsicmp(ext, L".blade.php") == 0 ||
        _wcsicmp(ext, L".twig") == 0 || _wcsicmp(ext, L".angular-html") == 0)
        return CodeLang::HtmlXml;

    // CSS / Stylesheets
    if (_wcsicmp(ext, L".css") == 0 || _wcsicmp(ext, L".scss") == 0 || _wcsicmp(ext, L".sass") == 0 ||
        _wcsicmp(ext, L".less") == 0 || _wcsicmp(ext, L".styl") == 0 || _wcsicmp(ext, L".stylus") == 0 ||
        _wcsicmp(ext, L".qss") == 0 || _wcsicmp(ext, L".postcss") == 0)
        return CodeLang::Css;

    // JSON
    if (_wcsicmp(ext, L".json") == 0 || _wcsicmp(ext, L".jsonc") == 0 || _wcsicmp(ext, L".json5") == 0 ||
        _wcsicmp(ext, L".jsonl") == 0 || _wcsicmp(ext, L".geojson") == 0 || _wcsicmp(ext, L".webmanifest") == 0 ||
        _wcsicmp(ext, L".topojson") == 0)
        return CodeLang::Json;

    // YAML
    if (_wcsicmp(ext, L".yaml") == 0 || _wcsicmp(ext, L".yml") == 0 || _wcsicmp(ext, L".clang-format") == 0 ||
        _wcsicmp(ext, L".clang-tidy") == 0)
        return CodeLang::Yaml;

    // TOML / INI / Properties / Config
    if (_wcsicmp(ext, L".toml") == 0 || _wcsicmp(ext, L".ini") == 0 || _wcsicmp(ext, L".cfg") == 0 ||
        _wcsicmp(ext, L".conf") == 0 || _wcsicmp(ext, L".env") == 0 || _wcsicmp(ext, L".properties") == 0 ||
        _wcsicmp(ext, L".editorconfig") == 0 || _wcsicmp(ext, L".inf") == 0 || _wcsicmp(ext, L".reg") == 0 ||
        _wcsicmp(ext, L".gitconfig") == 0 || _wcsicmp(ext, L".gitmodules") == 0 || _wcsicmp(ext, L".prefs") == 0 ||
        _wcsicmp(ext, L".desktop") == 0 || _wcsicmp(ext, L".service") == 0 || _wcsicmp(ext, L".htaccess") == 0)
        return CodeLang::TomlIni;

    // SQL
    if (_wcsicmp(ext, L".sql") == 0 || _wcsicmp(ext, L".cql") == 0 || _wcsicmp(ext, L".pgsql") == 0 ||
        _wcsicmp(ext, L".mysql") == 0 || _wcsicmp(ext, L".plsql") == 0 || _wcsicmp(ext, L".sqlite") == 0 ||
        _wcsicmp(ext, L".hql") == 0 || _wcsicmp(ext, L".prql") == 0 || _wcsicmp(ext, L".kusto") == 0)
        return CodeLang::Sql;

    // Markdown / Documentation
    if (_wcsicmp(ext, L".md") == 0 || _wcsicmp(ext, L".markdown") == 0 || _wcsicmp(ext, L".mdown") == 0 ||
        _wcsicmp(ext, L".mkdn") == 0 || _wcsicmp(ext, L".mkd") == 0 || _wcsicmp(ext, L".mdx") == 0 ||
        _wcsicmp(ext, L".rmd") == 0 || _wcsicmp(ext, L".asciidoc") == 0 || _wcsicmp(ext, L".adoc") == 0 ||
        _wcsicmp(ext, L".ad") == 0 || _wcsicmp(ext, L".rst") == 0)
        return CodeLang::Markdown;

    // PowerShell
    if (_wcsicmp(ext, L".ps1") == 0 || _wcsicmp(ext, L".psm1") == 0 || _wcsicmp(ext, L".psd1") == 0 ||
        _wcsicmp(ext, L".ps1xml") == 0)
        return CodeLang::PowerShell;

    // Windows Batch
    if (_wcsicmp(ext, L".bat") == 0 || _wcsicmp(ext, L".cmd") == 0 || _wcsicmp(ext, L".batch") == 0)
        return CodeLang::Batch;

    // Shell Scripts
    if (_wcsicmp(ext, L".sh") == 0 || _wcsicmp(ext, L".bash") == 0 || _wcsicmp(ext, L".zsh") == 0 ||
        _wcsicmp(ext, L".fish") == 0 || _wcsicmp(ext, L".ksh") == 0 || _wcsicmp(ext, L".csh") == 0 ||
        _wcsicmp(ext, L".tcsh") == 0)
        return CodeLang::Shell;

    // CMake
    if (_wcsicmp(ext, L".cmake") == 0 || _wcsicmp(ext, L".cmake.in") == 0) return CodeLang::CMake;

    // Docker
    if (_wcsicmp(ext, L".dockerfile") == 0) return CodeLang::Docker;

    // PHP
    if (_wcsicmp(ext, L".php") == 0 || _wcsicmp(ext, L".phtml") == 0 || _wcsicmp(ext, L".php3") == 0 ||
        _wcsicmp(ext, L".php4") == 0 || _wcsicmp(ext, L".php5") == 0 || _wcsicmp(ext, L".phps") == 0)
        return CodeLang::Php;

    // Ruby
    if (_wcsicmp(ext, L".rb") == 0 || _wcsicmp(ext, L".rake") == 0 || _wcsicmp(ext, L".gemspec") == 0 ||
        _wcsicmp(ext, L".erb") == 0 || _wcsicmp(ext, L".rabl") == 0 || _wcsicmp(ext, L".podspec") == 0)
        return CodeLang::Ruby;

    // Lua
    if (_wcsicmp(ext, L".lua") == 0 || _wcsicmp(ext, L".luau") == 0) return CodeLang::Lua;

    // Swift
    if (_wcsicmp(ext, L".swift") == 0) return CodeLang::Swift;

    // Zig
    if (_wcsicmp(ext, L".zig") == 0 || _wcsicmp(ext, L".zon") == 0) return CodeLang::Zig;

    // Assembly
    if (_wcsicmp(ext, L".asm") == 0 || _wcsicmp(ext, L".s") == 0 || _wcsicmp(ext, L".nasm") == 0 ||
        _wcsicmp(ext, L".yasm") == 0 || _wcsicmp(ext, L".inc") == 0)
        return CodeLang::Assembly;

    // Shaders
    if (_wcsicmp(ext, L".hlsl") == 0 || _wcsicmp(ext, L".glsl") == 0 || _wcsicmp(ext, L".vert") == 0 ||
        _wcsicmp(ext, L".frag") == 0 || _wcsicmp(ext, L".geom") == 0 || _wcsicmp(ext, L".comp") == 0 ||
        _wcsicmp(ext, L".wgsl") == 0 || _wcsicmp(ext, L".shader") == 0 || _wcsicmp(ext, L".shaderlab") == 0)
        return CodeLang::Shader;

    // LaTeX / TeX
    if (_wcsicmp(ext, L".tex") == 0 || _wcsicmp(ext, L".latex") == 0 || _wcsicmp(ext, L".sty") == 0 ||
        _wcsicmp(ext, L".cls") == 0 || _wcsicmp(ext, L".bib") == 0 || _wcsicmp(ext, L".bibtex") == 0)
        return CodeLang::Latex;

    // Diff
    if (_wcsicmp(ext, L".diff") == 0 || _wcsicmp(ext, L".patch") == 0) return CodeLang::Diff;

    // Solidity / Smart contracts
    if (_wcsicmp(ext, L".sol") == 0 || _wcsicmp(ext, L".vyper") == 0 || _wcsicmp(ext, L".cairo") == 0)
        return CodeLang::Solidity;

    // GraphQL
    if (_wcsicmp(ext, L".graphql") == 0 || _wcsicmp(ext, L".gql") == 0) return CodeLang::GraphQL;

    // Lisp / Clojure
    if (_wcsicmp(ext, L".lisp") == 0 || _wcsicmp(ext, L".lsp") == 0 || _wcsicmp(ext, L".cl") == 0 ||
        _wcsicmp(ext, L".el") == 0 || _wcsicmp(ext, L".clj") == 0 || _wcsicmp(ext, L".cljs") == 0 ||
        _wcsicmp(ext, L".cljc") == 0 || _wcsicmp(ext, L".edn") == 0 || _wcsicmp(ext, L".rkt") == 0 ||
        _wcsicmp(ext, L".scm") == 0)
        return CodeLang::Lisp;

    // Haskell
    if (_wcsicmp(ext, L".hs") == 0 || _wcsicmp(ext, L".lhs") == 0 || _wcsicmp(ext, L".cabal") == 0 ||
        _wcsicmp(ext, L".purescript") == 0 || _wcsicmp(ext, L".purs") == 0)
        return CodeLang::Haskell;

    // Erlang / Elixir
    if (_wcsicmp(ext, L".erl") == 0 || _wcsicmp(ext, L".hrl") == 0 || _wcsicmp(ext, L".ex") == 0 ||
        _wcsicmp(ext, L".exs") == 0)
        return CodeLang::Erlang;

    // Fortran
    if (_wcsicmp(ext, L".f") == 0 || _wcsicmp(ext, L".for") == 0 || _wcsicmp(ext, L".f90") == 0 ||
        _wcsicmp(ext, L".f95") == 0 || _wcsicmp(ext, L".f03") == 0 || _wcsicmp(ext, L".f08") == 0)
        return CodeLang::Fortran;

    // Pascal
    if (_wcsicmp(ext, L".pas") == 0 || _wcsicmp(ext, L".pp") == 0 || _wcsicmp(ext, L".dpr") == 0)
        return CodeLang::Pascal;

    // Ada
    if (_wcsicmp(ext, L".ada") == 0 || _wcsicmp(ext, L".adb") == 0 || _wcsicmp(ext, L".ads") == 0) return CodeLang::Ada;

    // VHDL / Verilog
    if (_wcsicmp(ext, L".vhd") == 0 || _wcsicmp(ext, L".vhdl") == 0) return CodeLang::VHDL;
    if (_wcsicmp(ext, L".v") == 0 || _wcsicmp(ext, L".vh") == 0 || _wcsicmp(ext, L".sv") == 0 ||
        _wcsicmp(ext, L".svh") == 0)
        return CodeLang::Verilog;

    // R
    if (_wcsicmp(ext, L".r") == 0 || _wcsicmp(ext, L".R") == 0) return CodeLang::R;

    // Perl
    if (_wcsicmp(ext, L".pl") == 0 || _wcsicmp(ext, L".pm") == 0 || _wcsicmp(ext, L".t") == 0) return CodeLang::Perl;

    return CodeLang::Generic;
}

static bool ReadStreamBytes(IStream* stream, std::vector<uint8_t>& out) {
    if (!stream) return false;
    STATSTG stat{};
    if (FAILED(stream->Stat(&stat, STATFLAG_NONAME))) return false;
    ULARGE_INTEGER sz = stat.cbSize;
    if (sz.QuadPart == 0 || sz.QuadPart > 100 * 1024 * 1024) return false;
    out.resize((size_t)sz.QuadPart);
    LARGE_INTEGER zero{};
    stream->Seek(zero, STREAM_SEEK_SET, nullptr);
    ULONG read = 0;
    HRESULT hr = stream->Read(out.data(), (ULONG)out.size(), &read);
    return SUCCEEDED(hr) && read == out.size();
}

static std::wstring DecodeToWString(const uint8_t* data, size_t size) {
    if (!data || size == 0) return {};

    // UTF-16 LE BOM
    if (size >= 2 && data[0] == 0xFF && data[1] == 0xFE) {
        size_t wchars = (size - 2) / sizeof(wchar_t);
        return std::wstring((const wchar_t*)(data + 2), wchars);
    }
    // UTF-16 BE BOM
    if (size >= 2 && data[0] == 0xFE && data[1] == 0xFF) {
        size_t wchars = (size - 2) / 2;
        std::wstring s;
        s.reserve(wchars);
        for (size_t i = 2; i + 1 < size; i += 2) {
            wchar_t ch = (wchar_t)(((uint16_t)data[i] << 8) | (uint16_t)data[i + 1]);
            s.push_back(ch);
        }
        return s;
    }

    // UTF-8 BOM
    size_t offset = 0;
    if (size >= 3 && data[0] == 0xEF && data[1] == 0xBB && data[2] == 0xBF) {
        offset = 3;
    }

    // Try UTF-8 conversion
    int req = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (const char*)(data + offset), (int)(size - offset),
                                  nullptr, 0);
    if (req > 0) {
        std::wstring s(req, L'\0');
        MultiByteToWideChar(CP_UTF8, 0, (const char*)(data + offset), (int)(size - offset), s.data(), req);
        return s;
    }

    // Fallback to ANSI / Windows-1252
    req = MultiByteToWideChar(CP_ACP, 0, (const char*)(data + offset), (int)(size - offset), nullptr, 0);
    if (req > 0) {
        std::wstring s(req, L'\0');
        MultiByteToWideChar(CP_ACP, 0, (const char*)(data + offset), (int)(size - offset), s.data(), req);
        return s;
    }

    return {};
}

static DWORD ReadCodeRegSetting(const wchar_t* name, DWORD defVal) {
    HKEY hKey = nullptr;
    DWORD val = defVal;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\ShellThumbs\\Settings", 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        DWORD cb = sizeof(val);
        RegQueryValueExW(hKey, name, nullptr, nullptr, (LPBYTE)&val, &cb);
        RegCloseKey(hKey);
    }
    return val;
}

static std::vector<std::wstring> SplitLines(const std::wstring& text) {
    DWORD wrapMode = ReadCodeRegSetting(L"CodeWordWrap", 1);
    size_t wrapCol = (wrapMode == 0) ? 0 : 120; // 0 = off, >0 = wrap column

    std::vector<std::wstring> rawLines;
    size_t start = 0;
    while (start < text.size()) {
        size_t pos = text.find_first_of(L"\r\n", start);
        if (pos == std::wstring::npos) {
            rawLines.push_back(text.substr(start));
            break;
        }
        rawLines.push_back(text.substr(start, pos - start));
        if (text[pos] == L'\r' && pos + 1 < text.size() && text[pos + 1] == L'\n') {
            start = pos + 2;
        } else {
            start = pos + 1;
        }
    }
    if (rawLines.empty()) rawLines.push_back(L"");

    if (wrapCol == 0) return rawLines;

    std::vector<std::wstring> lines;
    for (const auto& l : rawLines) {
        if (l.size() <= wrapCol) {
            lines.push_back(l);
            continue;
        }
        size_t offset = 0;
        while (offset < l.size()) {
            size_t rem = l.size() - offset;
            if (rem <= wrapCol) {
                lines.push_back(l.substr(offset));
                break;
            }
            size_t splitAt = offset + wrapCol;
            if (wrapMode == 2) { // Word boundary
                size_t space = l.rfind(L' ', splitAt);
                if (space != std::wstring::npos && space > offset + 20) {
                    splitAt = space + 1;
                }
            }
            lines.push_back(l.substr(offset, splitAt - offset));
            offset = splitAt;
        }
    }
    return lines;
}

// Case-sensitive or insensitive word matching against constant word list
static bool MatchesWord(std::wstring_view word, const std::initializer_list<const wchar_t*>& list,
                        bool caseInsensitive = false) {
    for (const wchar_t* item : list) {
        if (caseInsensitive) {
            if (word.size() == wcslen(item) && _wcsicmp(word.data(), item) == 0) return true;
        } else {
            if (word.compare(item) == 0) return true;
        }
    }
    return false;
}

static bool IsIdentStart(wchar_t ch) {
    return (ch >= L'a' && ch <= L'z') || (ch >= L'A' && ch <= L'Z') || ch == L'_' || ch == L'$';
}

static bool IsIdentChar(wchar_t ch) {
    return IsIdentStart(ch) || (ch >= L'0' && ch <= L'9') || ch == L'-';
}

static bool IsDigit(wchar_t ch) {
    return ch >= L'0' && ch <= L'9';
}

static bool ShouldUseDarkMode() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", 0,
                      KEY_READ, &hKey) == ERROR_SUCCESS) {
        DWORD val = 1;
        DWORD cb = sizeof(val);
        if (RegQueryValueExW(hKey, L"AppsUseLightTheme", nullptr, nullptr, (LPBYTE)&val, &cb) == ERROR_SUCCESS) {
            RegCloseKey(hKey);
            return val == 0;
        }
        RegCloseKey(hKey);
    }
    return true; // default dark studio
}

// ─────────────────────────────────────────────────────────────────────────────
// Themes: Canonical VS Code Dark+ and Light+ Palettes
// ─────────────────────────────────────────────────────────────────────────────
struct CodeTheme {
    COLORREF bg;
    COLORREF gutterBg;
    COLORREF gutterText;
    COLORREF gutterBorder;
    COLORREF defaultText;
    COLORREF comment;
    COLORREF docComment;
    COLORREF string;
    COLORREF stringEscape;
    COLORREF stringRegex;
    COLORREF constantNumeric;
    COLORREF constantLanguage;
    COLORREF keyword;
    COLORREF keywordControl;
    COLORREF keywordOperator;
    COLORREF storageType;
    COLORREF entityNameType;
    COLORREF entityNameFunction;
    COLORREF entityNameTag;
    COLORREF punctuationTag;
    COLORREF entityAttribute;
    COLORREF variableProperty;
    COLORREF variable;
    COLORREF preprocessor;
    COLORREF markdownHeader;
    COLORREF markdownCode;
    COLORREF markdownLink;
    COLORREF bracket0;
    COLORREF bracket1;
    COLORREF bracket2;
};

static CodeTheme GetTheme(bool dark) {
    CodeTheme t;
    if (dark) {
        // VS Code Dark+ Theme
        t.bg = RGB(30, 30, 30);                    // #1E1E1E
        t.gutterBg = RGB(30, 30, 30);              // #1E1E1E
        t.gutterText = RGB(133, 133, 133);         // #858585
        t.gutterBorder = RGB(51, 51, 51);          // #333333
        t.defaultText = RGB(212, 212, 212);        // #D4D4D4
        t.comment = RGB(106, 153, 85);             // #6A9955
        t.docComment = RGB(106, 153, 85);          // #6A9955
        t.string = RGB(206, 145, 120);             // #CE9178
        t.stringEscape = RGB(215, 186, 125);       // #D7BA7D
        t.stringRegex = RGB(209, 105, 105);        // #D16969
        t.constantNumeric = RGB(181, 206, 168);    // #B5CEA8
        t.constantLanguage = RGB(86, 156, 214);    // #569CD6
        t.keyword = RGB(86, 156, 214);             // #569CD6
        t.keywordControl = RGB(197, 134, 192);     // #C586C0
        t.keywordOperator = RGB(212, 212, 212);    // #D4D4D4
        t.storageType = RGB(86, 156, 214);         // #569CD6
        t.entityNameType = RGB(78, 201, 176);      // #4EC9B0
        t.entityNameFunction = RGB(220, 220, 170); // #DCDCAA
        t.entityNameTag = RGB(86, 156, 214);       // #569CD6
        t.punctuationTag = RGB(128, 128, 128);     // #808080
        t.entityAttribute = RGB(156, 220, 254);    // #9CDCFE
        t.variableProperty = RGB(156, 220, 254);   // #9CDCFE
        t.variable = RGB(156, 220, 254);           // #9CDCFE
        t.preprocessor = RGB(86, 156, 214);        // #569CD6
        t.markdownHeader = RGB(86, 156, 214);      // #569CD6
        t.markdownCode = RGB(206, 145, 120);       // #CE9178
        t.markdownLink = RGB(156, 220, 254);       // #9CDCFE
        t.bracket0 = RGB(255, 215, 0);             // #FFD700 Gold
        t.bracket1 = RGB(218, 112, 214);           // #DA70D6 Orchid
        t.bracket2 = RGB(135, 206, 235);           // #87CEEB Sky Blue
    } else {
        // VS Code Light+ Theme
        t.bg = RGB(255, 255, 255);               // #FFFFFF
        t.gutterBg = RGB(248, 249, 250);         // #F8F9FA
        t.gutterText = RGB(133, 133, 133);       // #858585
        t.gutterBorder = RGB(229, 229, 229);     // #E5E5E5
        t.defaultText = RGB(30, 30, 30);         // #1E1E1E
        t.comment = RGB(0, 128, 0);              // #008000
        t.docComment = RGB(0, 128, 0);           // #008000
        t.string = RGB(163, 21, 21);             // #A31515
        t.stringEscape = RGB(238, 0, 0);         // #EE0000
        t.stringRegex = RGB(129, 31, 63);        // #811F3F
        t.constantNumeric = RGB(9, 134, 88);     // #098658
        t.constantLanguage = RGB(0, 0, 255);     // #0000FF
        t.keyword = RGB(0, 0, 255);              // #0000FF
        t.keywordControl = RGB(175, 0, 219);     // #AF00DB
        t.keywordOperator = RGB(30, 30, 30);     // #1E1E1E
        t.storageType = RGB(0, 0, 255);          // #0000FF
        t.entityNameType = RGB(38, 127, 153);    // #267F99
        t.entityNameFunction = RGB(121, 94, 38); // #795E26
        t.entityNameTag = RGB(128, 0, 0);        // #800000
        t.punctuationTag = RGB(128, 0, 0);       // #800000
        t.entityAttribute = RGB(0, 112, 193);    // #0070C1
        t.variableProperty = RGB(0, 16, 128);    // #001080
        t.variable = RGB(0, 16, 128);            // #001080
        t.preprocessor = RGB(0, 0, 255);         // #0000FF
        t.markdownHeader = RGB(0, 0, 255);       // #0000FF
        t.markdownCode = RGB(163, 21, 21);       // #A31515
        t.markdownLink = RGB(0, 112, 193);       // #0070C1
        t.bracket0 = RGB(4, 81, 165);            // #0451A5
        t.bracket1 = RGB(129, 31, 144);          // #811F90
        t.bracket2 = RGB(121, 94, 38);           // #795E26
    }
    return t;
}

static COLORREF GetTokenColor(Scope scope, const CodeTheme& th) {
    switch (scope) {
    case Scope::Comment:
        return th.comment;
    case Scope::DocComment:
        return th.docComment;
    case Scope::String:
        return th.string;
    case Scope::StringEscape:
        return th.stringEscape;
    case Scope::StringRegex:
        return th.stringRegex;
    case Scope::ConstantNumeric:
        return th.constantNumeric;
    case Scope::ConstantLanguage:
        return th.constantLanguage;
    case Scope::Keyword:
        return th.keyword;
    case Scope::KeywordControl:
        return th.keywordControl;
    case Scope::KeywordOperator:
        return th.keywordOperator;
    case Scope::StorageType:
        return th.storageType;
    case Scope::EntityNameType:
        return th.entityNameType;
    case Scope::EntityNameFunction:
        return th.entityNameFunction;
    case Scope::EntityNameTag:
        return th.entityNameTag;
    case Scope::PunctuationTag:
        return th.punctuationTag;
    case Scope::EntityAttribute:
        return th.entityAttribute;
    case Scope::VariableProperty:
        return th.variableProperty;
    case Scope::Variable:
        return th.variable;
    case Scope::Preprocessor:
        return th.preprocessor;
    case Scope::MarkdownHeader:
        return th.markdownHeader;
    case Scope::MarkdownCode:
        return th.markdownCode;
    case Scope::MarkdownLink:
        return th.markdownLink;
    case Scope::BracketGold:
        return th.bracket0;
    case Scope::BracketOrchid:
        return th.bracket1;
    case Scope::BracketSkyBlue:
        return th.bracket2;
    default:
        return th.defaultText;
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Dedicated TextMate Batch Grammar Lexer (bat.json 1:1 match)
// ─────────────────────────────────────────────────────────────────────────────
static std::vector<TokenRun> TokenizeBatchLine(const std::wstring& line) {
    std::vector<TokenRun> runs;
    int n = (int)line.size();
    if (n == 0) return runs;

    int i = 0;

    // Check for comments & labels at start of line
    int firstNonSpace = 0;
    while (firstNonSpace < n && (line[firstNonSpace] == L' ' || line[firstNonSpace] == L'\t'))
        firstNonSpace++;
    if (firstNonSpace < n) {
        int checkPos = firstNonSpace;
        if (line[checkPos] == L'@') checkPos++;
        while (checkPos < n && (line[checkPos] == L' ' || line[checkPos] == L'\t'))
            checkPos++;

        if (checkPos + 1 < n && line[checkPos] == L':' && line[checkPos + 1] == L':') {
            runs.push_back({0, n, Scope::Comment});
            return runs;
        }
        if (checkPos + 3 <= n) {
            std::wstring r = line.substr(checkPos, 3);
            if (_wcsicmp(r.c_str(), L"rem") == 0 && (checkPos + 3 == n || line[checkPos + 3] == L' ' ||
                                                     line[checkPos + 3] == L'\t' || line[checkPos + 3] == L'.')) {
                runs.push_back({0, n, Scope::Comment});
                return runs;
            }
        }
        if (line[firstNonSpace] == L':' && firstNonSpace + 1 < n && line[firstNonSpace + 1] != L':') {
            runs.push_back({0, n, Scope::Keyword});
            return runs;
        }
    }

    static const std::unordered_set<std::wstring> s_batchKeywords = {L"if",
                                                                     L"else",
                                                                     L"not",
                                                                     L"exist",
                                                                     L"defined",
                                                                     L"errorlevel",
                                                                     L"cmdextversion",
                                                                     L"for",
                                                                     L"in",
                                                                     L"do",
                                                                     L"call",
                                                                     L"exit",
                                                                     L"goto",
                                                                     L"shift",
                                                                     L"enabledelayedexpansion",
                                                                     L"disabledelayedexpansion",
                                                                     L"enableextensions",
                                                                     L"disableextensions",
                                                                     L"equ",
                                                                     L"neq",
                                                                     L"lss",
                                                                     L"leq",
                                                                     L"gtr",
                                                                     L"geq",
                                                                     L"nul",
                                                                     L"echo",
                                                                     L"off",
                                                                     L"on",
                                                                     L"set",
                                                                     L"setlocal",
                                                                     L"endlocal",
                                                                     L"copy",
                                                                     L"del",
                                                                     L"erase",
                                                                     L"mkdir",
                                                                     L"md",
                                                                     L"rmdir",
                                                                     L"rd",
                                                                     L"move",
                                                                     L"ren",
                                                                     L"rename",
                                                                     L"type",
                                                                     L"cls",
                                                                     L"pause",
                                                                     L"start",
                                                                     L"title",
                                                                     L"color",
                                                                     L"pushd",
                                                                     L"popd",
                                                                     L"cd",
                                                                     L"chdir",
                                                                     L"dir",
                                                                     L"attrib",
                                                                     L"chcp",
                                                                     L"find",
                                                                     L"findstr",
                                                                     L"taskkill",
                                                                     L"tasklist",
                                                                     L"reg",
                                                                     L"robocopy",
                                                                     L"xcopy",
                                                                     L"choice",
                                                                     L"timeout",
                                                                     L"path",
                                                                     L"assoc",
                                                                     L"ftype",
                                                                     L"subst",
                                                                     L"where",
                                                                     L"curl",
                                                                     L"tar",
                                                                     L"powershell",
                                                                     L"ping",
                                                                     L"ipconfig"};

    while (i < n) {
        wchar_t ch = line[i];

        // Whitespace
        if (ch == L' ' || ch == L'\t') {
            int start = i++;
            while (i < n && (line[i] == L' ' || line[i] == L'\t'))
                i++;
            runs.push_back({start, i - start, Scope::Default});
            continue;
        }

        // @ operator: keyword.operator.at.batchfile (#569cd6)
        if (ch == L'@') {
            runs.push_back({i, 1, Scope::Keyword});
            i++;
            continue;
        }

        // String "..."
        if (ch == L'"') {
            int strStart = i++;
            // Check for set "VAR=value" pattern
            int equalsPos = -1;
            int lookAhead = i;
            while (lookAhead < n && line[lookAhead] != L'"' && line[lookAhead] != L' ' && line[lookAhead] != L'\t') {
                if (line[lookAhead] == L'=') {
                    equalsPos = lookAhead;
                    break;
                }
                lookAhead++;
            }
            if (equalsPos > i) {
                // Quotes around assignment: "VAR=
                runs.push_back({strStart, 1, Scope::String});
                runs.push_back({i, equalsPos - i, Scope::Variable});
                runs.push_back({equalsPos, 1, Scope::Keyword});
                i = equalsPos + 1;
                strStart = i;
            }

            while (i < n && line[i] != L'"') {
                if (line[i] == L'%' || line[i] == L'!') {
                    if (i > strStart) {
                        runs.push_back({strStart, i - strStart, Scope::String});
                    }
                    wchar_t varDelimiter = line[i];
                    int varStart = i++;
                    if (varDelimiter == L'%' && i < n && line[i] == L'~') {
                        while (i < n && line[i] != L' ' && line[i] != L'\\' && line[i] != L'/' && line[i] != L'"' &&
                               line[i] != L';' && line[i] != L'=')
                            i++;
                        runs.push_back({varStart, i - varStart, Scope::Variable});
                    } else if (varDelimiter == L'%' && i < n && (iswdigit(line[i]) || line[i] == L'*')) {
                        i++;
                        runs.push_back({varStart, i - varStart, Scope::Variable});
                    } else {
                        while (i < n && line[i] != varDelimiter && line[i] != L'"' && line[i] != L' ' &&
                               line[i] != L'\t')
                            i++;
                        if (i < n && line[i] == varDelimiter) i++;
                        runs.push_back({varStart, i - varStart, Scope::Variable});
                    }
                    strStart = i;
                } else {
                    i++;
                }
            }
            if (i < n && line[i] == L'"') i++; // include closing quote
            if (i > strStart) {
                runs.push_back({strStart, i - strStart, Scope::String});
            }
            continue;
        }

        // Variables: %VAR%, %~dp0, %0..%9, !VAR!
        if (ch == L'%' || ch == L'!') {
            int varStart = i++;
            if (ch == L'%' && i < n && line[i] == L'~') {
                while (i < n && line[i] != L' ' && line[i] != L'\\' && line[i] != L'/' && line[i] != L'"' &&
                       line[i] != L';' && line[i] != L'=')
                    i++;
                runs.push_back({varStart, i - varStart, Scope::Variable});
                continue;
            } else if (ch == L'%' && i < n && (iswdigit(line[i]) || line[i] == L'*')) {
                i++;
                runs.push_back({varStart, i - varStart, Scope::Variable});
                continue;
            } else {
                while (i < n && line[i] != ch && line[i] != L' ' && line[i] != L'\t' && line[i] != L'"' &&
                       line[i] != L'(' && line[i] != L')')
                    i++;
                if (i < n && line[i] == ch) i++;
                runs.push_back({varStart, i - varStart, Scope::Variable});
                continue;
            }
        }

        // Comparison ==
        if (ch == L'=' && i + 1 < n && line[i + 1] == L'=') {
            runs.push_back({i, 2, Scope::Keyword});
            i += 2;
            continue;
        }

        // Redirection & conditional operators: >, >>, <, |, ||, &, &&
        if (ch == L'>' || ch == L'<' || ch == L'|' || ch == L'&') {
            int opStart = i++;
            if (i < n && (line[i] == ch || (ch == L'>' && line[i] == L'&'))) i++;
            runs.push_back({opStart, i - opStart, Scope::Keyword});
            continue;
        }

        // Parentheses: Plain default in batch (bat.json punctuation.section.group)
        if (ch == L'(' || ch == L')') {
            runs.push_back({i, 1, Scope::Default});
            i++;
            continue;
        }

        // Numbers: e.g. 0, 1, 0x10, etc.
        if (iswdigit(ch) &&
            (i == 0 || line[i - 1] == L' ' || line[i - 1] == L'\t' || line[i - 1] == L'=' || line[i - 1] == L'(')) {
            int numStart = i++;
            while (i < n && (iswxdigit(line[i]) || line[i] == L'x' || line[i] == L'X'))
                i++;
            if (i == n || line[i] == L' ' || line[i] == L'\t' || line[i] == L')' || line[i] == L'&' ||
                line[i] == L'|' || line[i] == L'\r' || line[i] == L'\n') {
                runs.push_back({numStart, i - numStart, Scope::ConstantNumeric});
                continue;
            } else {
                i = numStart; // backtrack
            }
        }

        // Identifiers / Words
        if (iswalnum(ch) || ch == L'_') {
            int wordStart = i++;
            while (i < n && (iswalnum(line[i]) || line[i] == L'_'))
                i++;
            std::wstring word = line.substr(wordStart, i - wordStart);

            // Special handling for echo
            if (_wcsicmp(word.c_str(), L"echo") == 0) {
                runs.push_back({wordStart, (int)word.size(), Scope::Keyword});
                // Check if followed by " off" or " on"
                int p = i;
                while (p < n && (line[p] == L' ' || line[p] == L'\t'))
                    p++;
                if (p + 3 <= n && _wcsicmp(line.substr(p, 3).c_str(), L"off") == 0 &&
                    (p + 3 == n || line[p + 3] == L' ' || line[p + 3] == L'\t' || line[p + 3] == L'&' ||
                     line[p + 3] == L'|' || line[p + 3] == L'\r' || line[p + 3] == L'\n')) {
                    if (p > i) runs.push_back({i, p - i, Scope::Default});
                    runs.push_back({p, 3, Scope::Keyword});
                    i = p + 3;
                } else if (p + 2 <= n && _wcsicmp(line.substr(p, 2).c_str(), L"on") == 0 &&
                           (p + 2 == n || line[p + 2] == L' ' || line[p + 2] == L'\t' || line[p + 2] == L'&' ||
                            line[p + 2] == L'|' || line[p + 2] == L'\r' || line[p + 2] == L'\n')) {
                    if (p > i) runs.push_back({i, p - i, Scope::Default});
                    runs.push_back({p, 2, Scope::Keyword});
                    i = p + 2;
                } else {
                    // For anything else after echo, echo prints raw text until &, |, or end of line!
                    int textStart = i;
                    while (i < n && line[i] != L'&' && line[i] != L'|') {
                        if (line[i] == L'%' || line[i] == L'!') {
                            if (i > textStart) {
                                runs.push_back({textStart, i - textStart, Scope::Default});
                            }
                            wchar_t varDelim = line[i];
                            int vs = i++;
                            if (varDelim == L'%' && i < n && line[i] == L'~') {
                                while (i < n && line[i] != L' ' && line[i] != L'\\' && line[i] != L'/' &&
                                       line[i] != L'"' && line[i] != L';' && line[i] != L'=')
                                    i++;
                                runs.push_back({vs, i - vs, Scope::Variable});
                            } else if (varDelim == L'%' && i < n && (iswdigit(line[i]) || line[i] == L'*')) {
                                i++;
                                runs.push_back({vs, i - vs, Scope::Variable});
                            } else {
                                while (i < n && line[i] != varDelim && line[i] != L' ' && line[i] != L'\t' &&
                                       line[i] != L'&' && line[i] != L'|')
                                    i++;
                                if (i < n && line[i] == varDelim) i++;
                                runs.push_back({vs, i - vs, Scope::Variable});
                            }
                            textStart = i;
                        } else {
                            i++;
                        }
                    }
                    if (i > textStart) {
                        runs.push_back({textStart, i - textStart, Scope::Default});
                    }
                }
                continue;
            }

            std::wstring lowerWord = word;
            for (auto& c : lowerWord)
                c = towlower(c);

            if (s_batchKeywords.find(lowerWord) != s_batchKeywords.end()) {
                runs.push_back({wordStart, (int)word.size(), Scope::Keyword});
            } else {
                runs.push_back({wordStart, (int)word.size(), Scope::Default});
            }
            continue;
        }

        // Default character fallback (switches like /b, /v:m, /p:Configuration=Release, etc.)
        runs.push_back({i, 1, Scope::Default});
        i++;
    }

    return runs;
}

// ─────────────────────────────────────────────────────────────────────────────
// High-Fidelity TextMate Lexical Tokenizer
// ─────────────────────────────────────────────────────────────────────────────
static std::vector<TokenRun> TokenizeLine(const std::wstring& line, CodeLang lang, LineLexState& state) {
    std::vector<TokenRun> runs;
    int n = (int)line.size();
    if (n == 0) return runs;

    if (lang == CodeLang::Batch) {
        return TokenizeBatchLine(line);
    }

    int i = 0;

    // 1. Resume Multiline Block States
    if (state.block != BlockState::None) {
        int endPos = -1;
        Scope blockScope = Scope::Comment;

        switch (state.block) {
        case BlockState::CommentC: {
            size_t p = line.find(L"*/");
            if (p != std::wstring::npos) endPos = (int)p + 2;
            blockScope = Scope::Comment;
            break;
        }
        case BlockState::CommentHtml: {
            size_t p = line.find(L"-->");
            if (p != std::wstring::npos) endPos = (int)p + 3;
            blockScope = Scope::Comment;
            break;
        }
        case BlockState::CommentPowerShell: {
            size_t p = line.find(L"#>");
            if (p != std::wstring::npos) endPos = (int)p + 2;
            blockScope = Scope::Comment;
            break;
        }
        case BlockState::CommentLua: {
            size_t p = line.find(L"]]");
            if (p != std::wstring::npos) endPos = (int)p + 2;
            blockScope = Scope::Comment;
            break;
        }
        case BlockState::CommentHaskell: {
            size_t p = line.find(L"-}");
            if (p != std::wstring::npos) endPos = (int)p + 2;
            blockScope = Scope::Comment;
            break;
        }
        case BlockState::CommentPascal: {
            size_t p = line.find(L"*)");
            if (p != std::wstring::npos) endPos = (int)p + 2;
            blockScope = Scope::Comment;
            break;
        }
        case BlockState::StringTripleDouble: {
            size_t p = line.find(L"\"\"\"");
            if (p != std::wstring::npos) endPos = (int)p + 3;
            blockScope = (lang == CodeLang::Python) ? Scope::DocComment : Scope::String;
            break;
        }
        case BlockState::StringTripleSingle: {
            size_t p = line.find(L"'''");
            if (p != std::wstring::npos) endPos = (int)p + 3;
            blockScope = (lang == CodeLang::Python) ? Scope::DocComment : Scope::String;
            break;
        }
        case BlockState::StringBacktick: {
            size_t p = line.find(L"`");
            if (p != std::wstring::npos) endPos = (int)p + 1;
            blockScope = Scope::String;
            break;
        }
        case BlockState::StringRawCpp: {
            size_t p = line.find(L")\"");
            if (p != std::wstring::npos) endPos = (int)p + 2;
            blockScope = Scope::String;
            break;
        }
        default:
            break;
        }

        if (endPos == -1) {
            runs.push_back({0, n, blockScope});
            return runs;
        } else {
            runs.push_back({0, endPos, blockScope});
            i = endPos;
            state.block = BlockState::None;
        }
    }

    // 2. Line-Level Scanning
    while (i < n) {
        wchar_t ch = line[i];

        // Whitespace
        if (ch == L' ' || ch == L'\t') {
            int start = i++;
            while (i < n && (line[i] == L' ' || line[i] == L'\t'))
                i++;
            runs.push_back({start, i - start, Scope::Default});
            continue;
        }

        // Markdown Headings: '#' at start of line
        if (lang == CodeLang::Markdown && (i == 0 || (i > 0 && line[i - 1] == L' '))) {
            if (ch == L'#') {
                runs.push_back({i, n - i, Scope::MarkdownHeader});
                break;
            }
            if (ch == L'>') {
                runs.push_back({i, n - i, Scope::Comment});
                break;
            }
            if ((ch == L'-' || ch == L'*' || ch == L'+') && i + 1 < n && line[i + 1] == L' ') {
                runs.push_back({i, 2, Scope::BracketSkyBlue});
                i += 2;
                continue;
            }
        }

        // Markdown inline code `` `...` ``
        if (lang == CodeLang::Markdown && ch == L'`') {
            size_t p = line.find(L'`', i + 1);
            if (p != std::wstring::npos) {
                int len = (int)p + 1 - i;
                runs.push_back({i, len, Scope::MarkdownCode});
                i += len;
                continue;
            }
        }

        // Markdown links [text](url)
        if (lang == CodeLang::Markdown && ch == L'[') {
            size_t closeBracket = line.find(L']', i + 1);
            if (closeBracket != std::wstring::npos && closeBracket + 1 < line.size() &&
                line[closeBracket + 1] == L'(') {
                size_t closeParen = line.find(L')', closeBracket + 2);
                if (closeParen != std::wstring::npos) {
                    runs.push_back({i, (int)closeBracket + 1 - i, Scope::MarkdownLink});
                    runs.push_back({(int)closeBracket + 1, (int)closeParen + 1 - (int)closeBracket - 1, Scope::String});
                    i = (int)closeParen + 1;
                    continue;
                }
            }
        }

        // Line and Block Comments
        // C-style line comment: //
        if (ch == L'/' && i + 1 < n && line[i + 1] == L'/') {
            Scope cs = (i + 2 < n && (line[i + 2] == L'/' || line[i + 2] == L'!')) ? Scope::DocComment : Scope::Comment;
            runs.push_back({i, n - i, cs});
            break;
        }

        // C-style block comment: /*
        if (ch == L'/' && i + 1 < n && line[i + 1] == L'*') {
            Scope cs = (i + 2 < n && line[i + 2] == L'*') ? Scope::DocComment : Scope::Comment;
            size_t p = line.find(L"*/", i + 2);
            if (p == std::wstring::npos) {
                state.block = BlockState::CommentC;
                runs.push_back({i, n - i, cs});
                break;
            } else {
                int len = (int)p + 2 - i;
                runs.push_back({i, len, cs});
                i += len;
                continue;
            }
        }

        // HTML/XML comment: <!--
        if ((lang == CodeLang::HtmlXml || lang == CodeLang::Markdown) && ch == L'<' && i + 3 < n &&
            line.substr(i, 4) == L"<!--") {
            size_t p = line.find(L"-->", i + 4);
            if (p == std::wstring::npos) {
                state.block = BlockState::CommentHtml;
                runs.push_back({i, n - i, Scope::Comment});
                break;
            } else {
                int len = (int)p + 3 - i;
                runs.push_back({i, len, Scope::Comment});
                i += len;
                continue;
            }
        }

        // PowerShell block comment: <#
        if (lang == CodeLang::PowerShell && ch == L'<' && i + 1 < n && line[i + 1] == L'#') {
            size_t p = line.find(L"#>", i + 2);
            if (p == std::wstring::npos) {
                state.block = BlockState::CommentPowerShell;
                runs.push_back({i, n - i, Scope::Comment});
                break;
            } else {
                int len = (int)p + 2 - i;
                runs.push_back({i, len, Scope::Comment});
                i += len;
                continue;
            }
        }

        // Lua block comment: --[[
        if (lang == CodeLang::Lua && ch == L'-' && i + 3 < n && line.substr(i, 4) == L"--[[") {
            size_t p = line.find(L"]]", i + 4);
            if (p == std::wstring::npos) {
                state.block = BlockState::CommentLua;
                runs.push_back({i, n - i, Scope::Comment});
                break;
            } else {
                int len = (int)p + 2 - i;
                runs.push_back({i, len, Scope::Comment});
                i += len;
                continue;
            }
        }

        // Haskell block comment: {-
        if (lang == CodeLang::Haskell && ch == L'{' && i + 1 < n && line[i + 1] == L'-') {
            size_t p = line.find(L"-}", i + 2);
            if (p == std::wstring::npos) {
                state.block = BlockState::CommentHaskell;
                runs.push_back({i, n - i, Scope::Comment});
                break;
            } else {
                int len = (int)p + 2 - i;
                runs.push_back({i, len, Scope::Comment});
                i += len;
                continue;
            }
        }

        // Pascal block comment: (*
        if (lang == CodeLang::Pascal && ch == L'(' && i + 1 < n && line[i + 1] == L'*') {
            size_t p = line.find(L"*)", i + 2);
            if (p == std::wstring::npos) {
                state.block = BlockState::CommentPascal;
                runs.push_back({i, n - i, Scope::Comment});
                break;
            } else {
                int len = (int)p + 2 - i;
                runs.push_back({i, len, Scope::Comment});
                i += len;
                continue;
            }
        }

        // Hash Comments (#): Python, Shell, PowerShell, YAML, TOML, INI, Ruby, Perl, R, CMake, Docker
        if ((lang == CodeLang::Python || lang == CodeLang::Shell || lang == CodeLang::PowerShell ||
             lang == CodeLang::Yaml || lang == CodeLang::TomlIni || lang == CodeLang::Ruby || lang == CodeLang::Perl ||
             lang == CodeLang::R || lang == CodeLang::CMake || lang == CodeLang::Docker || lang == CodeLang::Php ||
             lang == CodeLang::Generic) &&
            ch == L'#') {
            runs.push_back({i, n - i, Scope::Comment});
            break;
        }

        // SQL & Ada line comment: --
        if ((lang == CodeLang::Sql || lang == CodeLang::Ada || lang == CodeLang::VHDL || lang == CodeLang::Lua ||
             lang == CodeLang::Haskell) &&
            ch == L'-' && i + 1 < n && line[i + 1] == L'-') {
            runs.push_back({i, n - i, Scope::Comment});
            break;
        }

        // INI / Assembly / Lisp comment: ;
        if ((lang == CodeLang::TomlIni || lang == CodeLang::Assembly || lang == CodeLang::Lisp) && ch == L';') {
            runs.push_back({i, n - i, Scope::Comment});
            break;
        }

        // Batch comments: REM / rem or ::
        if (lang == CodeLang::Batch) {
            if ((ch == L':' && i + 1 < n && line[i + 1] == L':') ||
                (i == 0 && (line.rfind(L"REM ", 0) == 0 || line.rfind(L"rem ", 0) == 0 ||
                            line.rfind(L"@rem ", 0) == 0 || line.rfind(L"@REM ", 0) == 0))) {
                runs.push_back({i, n - i, Scope::Comment});
                break;
            }
        }

        // Python / C# Triple Quoted Strings: """ or '''
        if ((lang == CodeLang::Python || lang == CodeLang::CSharp) && ch == L'"' && i + 2 < n && line[i + 1] == L'"' &&
            line[i + 2] == L'"') {
            Scope strScope = (lang == CodeLang::Python) ? Scope::DocComment : Scope::String;
            size_t p = line.find(L"\"\"\"", i + 3);
            if (p == std::wstring::npos) {
                state.block = BlockState::StringTripleDouble;
                runs.push_back({i, n - i, strScope});
                break;
            } else {
                int len = (int)p + 3 - i;
                runs.push_back({i, len, strScope});
                i += len;
                continue;
            }
        }
        if (lang == CodeLang::Python && ch == L'\'' && i + 2 < n && line[i + 1] == L'\'' && line[i + 2] == L'\'') {
            size_t p = line.find(L"'''", i + 3);
            if (p == std::wstring::npos) {
                state.block = BlockState::StringTripleSingle;
                runs.push_back({i, n - i, Scope::DocComment});
                break;
            } else {
                int len = (int)p + 3 - i;
                runs.push_back({i, len, Scope::DocComment});
                i += len;
                continue;
            }
        }

        // C++ Raw Strings: R"( ... )"
        if (lang == CodeLang::Cpp && ch == L'R' && i + 2 < n && line[i + 1] == L'"' && line[i + 2] == L'(') {
            size_t p = line.find(L")\"", i + 3);
            if (p == std::wstring::npos) {
                state.block = BlockState::StringRawCpp;
                runs.push_back({i, n - i, Scope::String});
                break;
            } else {
                int len = (int)p + 2 - i;
                runs.push_back({i, len, Scope::String});
                i += len;
                continue;
            }
        }

        // C# Verbatim Strings: @"..."
        if (lang == CodeLang::CSharp && (ch == L'@' || ch == L'$') && i + 1 < n && line[i + 1] == L'"') {
            int start = i;
            i += 2;
            while (i < n) {
                if (line[i] == L'"') {
                    if (i + 1 < n && line[i + 1] == L'"') {
                        i += 2;
                    } else {
                        i++;
                        break;
                    }
                } else {
                    i++;
                }
            }
            runs.push_back({start, i - start, Scope::String});
            continue;
        }

        // Template Literals (`` `...` ``): JS, TS, Go
        if ((lang == CodeLang::JavaScript || lang == CodeLang::TypeScript || lang == CodeLang::Go) && ch == L'`') {
            size_t p = line.find(L'`', i + 1);
            if (p == std::wstring::npos) {
                state.block = BlockState::StringBacktick;
                runs.push_back({i, n - i, Scope::String});
                break;
            } else {
                int len = (int)p + 1 - i;
                runs.push_back({i, len, Scope::String});
                i += len;
                continue;
            }
        }

        // Preprocessor (C/C++, C#, Rust macros, Solidity)
        if (ch == L'#' && (lang == CodeLang::Cpp || lang == CodeLang::CSharp || lang == CodeLang::Shader ||
                           lang == CodeLang::Solidity)) {
            int start = i++;
            while (i < n && (line[i] == L' ' || line[i] == L'\t'))
                i++;
            int kwStart = i;
            while (i < n && IsIdentChar(line[i]))
                i++;
            runs.push_back({start, i - start, Scope::Preprocessor});

            std::wstring_view dirName(line.data() + kwStart, i - kwStart);
            if (dirName == L"include" || dirName == L"import") {
                // Highlight system include <header> as string
                while (i < n && (line[i] == L' ' || line[i] == L'\t'))
                    i++;
                if (i < n && line[i] == L'<') {
                    int incStart = i++;
                    while (i < n && line[i] != L'>' && line[i] != L'\n')
                        i++;
                    if (i < n && line[i] == L'>') i++;
                    runs.push_back({incStart, i - incStart, Scope::String});
                }
            }
            continue;
        }

        // Regular Quoted Strings: "..." or '...'
        if (ch == L'"' || ch == L'\'') {
            wchar_t quote = ch;
            int start = i++;

            // Check if this string is a JSON key (followed by ':')
            bool isJsonKey = false;
            if (lang == CodeLang::Json) {
                size_t quoteEnd = line.find(quote, i);
                if (quoteEnd != std::wstring::npos) {
                    size_t colon = quoteEnd + 1;
                    while (colon < line.size() && (line[colon] == L' ' || line[colon] == L'\t'))
                        colon++;
                    if (colon < line.size() && line[colon] == L':') isJsonKey = true;
                }
            }

            Scope strScope = isJsonKey ? Scope::VariableProperty : Scope::String;

            while (i < n) {
                if (line[i] == L'\\' && i + 1 < n) {
                    // Escape sequence inside string
                    runs.push_back({start, i - start, strScope});
                    int escStart = i;
                    i += 2; // \n, \t, etc.
                    if (i - 1 < n &&
                        (line[escStart + 1] == L'x' || line[escStart + 1] == L'u' || line[escStart + 1] == L'U')) {
                        while (i < n && ((line[i] >= L'0' && line[i] <= L'9') || (line[i] >= L'a' && line[i] <= L'f') ||
                                         (line[i] >= L'A' && line[i] <= L'F')))
                            i++;
                    }
                    runs.push_back({escStart, i - escStart, Scope::StringEscape});
                    start = i;
                } else if (line[i] == quote) {
                    i++;
                    break;
                } else {
                    i++;
                }
            }
            if (i > start) {
                runs.push_back({start, i - start, strScope});
            }
            continue;
        }

        // Numbers: Hex, Binary, Octal, Floats, Decimals with suffixes
        if (IsDigit(ch) || (ch == L'.' && i + 1 < n && IsDigit(line[i + 1]))) {
            int start = i++;
            bool isHex = (ch == L'0' && i < n && (line[i] == L'x' || line[i] == L'X'));
            bool isBin = (ch == L'0' && i < n && (line[i] == L'b' || line[i] == L'B'));
            bool isOct = (ch == L'0' && i < n && (line[i] == L'o' || line[i] == L'O'));
            if (isHex || isBin || isOct) i++;

            while (i < n) {
                wchar_t c = line[i];
                if (isHex ? ((c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f') || (c >= L'A' && c <= L'F') ||
                             c == L'_')
                          : (IsDigit(c) || c == L'.' || c == L'e' || c == L'E' || c == L'+' || c == L'-' || c == L'f' ||
                             c == L'F' || c == L'u' || c == L'U' || c == L'l' || c == L'L' || c == L'd' || c == L'D' ||
                             c == L'm' || c == L'M' || c == L'_')) {
                    i++;
                } else {
                    break;
                }
            }
            runs.push_back({start, i - start, Scope::ConstantNumeric});
            continue;
        }

        // PowerShell Variables: $var, $PSScriptRoot, $_, $args
        if (lang == CodeLang::PowerShell && ch == L'$') {
            int start = i++;
            while (i < n && (IsIdentChar(line[i]) || line[i] == L':' || line[i] == L'_'))
                i++;
            runs.push_back({start, i - start, Scope::Variable});
            continue;
        }

        // PowerShell Cmdlet Parameters: -Path, -Force, -Recurse
        if (lang == CodeLang::PowerShell && ch == L'-' && i + 1 < n && IsIdentStart(line[i + 1])) {
            int start = i++;
            while (i < n && IsIdentChar(line[i]))
                i++;
            runs.push_back({start, i - start, Scope::EntityAttribute});
            continue;
        }

        // Shell Variables: $VAR, ${VAR}
        if (lang == CodeLang::Shell && ch == L'$') {
            int start = i++;
            if (i < n && line[i] == L'{') {
                while (i < n && line[i] != L'}')
                    i++;
                if (i < n) i++;
            } else {
                while (i < n && (IsIdentChar(line[i]) || line[i] == L'?' || line[i] == L'@' || line[i] == L'*' ||
                                 line[i] == L'#'))
                    i++;
            }
            runs.push_back({start, i - start, Scope::Variable});
            continue;
        }

        // Batch Variables: %VAR%, %~dp0, !VAR!
        if (lang == CodeLang::Batch && (ch == L'%' || ch == L'!')) {
            int start = i++;
            while (i < n && line[i] != ch && line[i] != L' ' && line[i] != L'\t')
                i++;
            if (i < n && line[i] == ch) i++;
            runs.push_back({start, i - start, Scope::Variable});
            continue;
        }

        // Batch Labels: :LABEL
        if (lang == CodeLang::Batch && ch == L':' && i + 1 < n && IsIdentStart(line[i + 1])) {
            int start = i++;
            while (i < n && IsIdentChar(line[i]))
                i++;
            runs.push_back({start, i - start, Scope::EntityNameType});
            continue;
        }

        // Rainbow Brackets
        if (ch == L'{' || ch == L'(' || ch == L'[') {
            Scope bt = Scope::BracketGold;
            int depth = (state.bracketDepth >= 0 ? state.bracketDepth : 0) % 3;
            if (depth == 1)
                bt = Scope::BracketOrchid;
            else if (depth == 2)
                bt = Scope::BracketSkyBlue;
            state.bracketDepth++;
            runs.push_back({i++, 1, bt});
            continue;
        }
        if (ch == L'}' || ch == L')' || ch == L']') {
            state.bracketDepth = (std::max)(0, state.bracketDepth - 1);
            Scope bt = Scope::BracketGold;
            int depth = state.bracketDepth % 3;
            if (depth == 1)
                bt = Scope::BracketOrchid;
            else if (depth == 2)
                bt = Scope::BracketSkyBlue;
            runs.push_back({i++, 1, bt});
            continue;
        }

        // HTML / XML / XAML Tag & Attribute Tokens
        if (lang == CodeLang::HtmlXml) {
            if (ch == L'<') {
                int start = i++;
                bool isClose = (i < n && line[i] == L'/');
                if (isClose) i++;

                // Tag delimiter
                runs.push_back({start, i - start, Scope::PunctuationTag});

                // Tag name immediately follows
                int tagStart = i;
                while (i < n && (IsIdentChar(line[i]) || line[i] == L':'))
                    i++;
                if (i > tagStart) {
                    runs.push_back({tagStart, i - tagStart, Scope::EntityNameTag});
                }
                state.inXmlTag = true;
                continue;
            }
            if (ch == L'>' || (ch == L'/' && i + 1 < n && line[i + 1] == L'>')) {
                int len = (ch == L'/') ? 2 : 1;
                runs.push_back({i, len, Scope::PunctuationTag});
                i += len;
                state.inXmlTag = false;
                continue;
            }
            if (state.inXmlTag && IsIdentStart(ch)) {
                // Attribute name inside tag
                int start = i++;
                while (i < n && (IsIdentChar(line[i]) || line[i] == L':'))
                    i++;
                runs.push_back({start, i - start, Scope::EntityAttribute});
                continue;
            }
        }

        // Identifiers and Keywords
        if (IsIdentStart(ch)) {
            int start = i++;
            while (i < n && IsIdentChar(line[i]))
                i++;
            std::wstring_view word(line.data() + start, i - start);

            // YAML / TOML / INI Key-value: key followed by ':' or '='
            if ((lang == CodeLang::Yaml || lang == CodeLang::TomlIni) && i < n &&
                (line[i] == L':' || line[i] == L'=')) {
                runs.push_back({start, i - start, Scope::VariableProperty});
                continue;
            }

            // Function invocation check: word followed by '('
            int peek = i;
            while (peek < n && (line[peek] == L' ' || line[peek] == L'\t'))
                peek++;
            bool isCall = (peek < n && line[peek] == L'(');

            Scope sc = Scope::Default;

            // Universal language constant checks
            if (MatchesWord(word, {L"true", L"false", L"null", L"nullptr", L"None", L"True", L"False", L"nil",
                                   L"undefined", L"NaN"})) {
                sc = Scope::ConstantLanguage;
            }
            // Universal this/self keywords
            else if (MatchesWord(word, {L"this", L"self", L"super", L"cls"})) {
                sc = Scope::Variable;
            }
            // Language-specific rules
            else {
                switch (lang) {
                case CodeLang::Cpp:
                    if (MatchesWord(word, {L"if", L"else", L"for", L"while", L"do", L"switch", L"case", L"default",
                                           L"break", L"continue", L"return", L"goto", L"try", L"catch", L"throw",
                                           L"co_return", L"co_yield", L"co_await"})) {
                        sc = Scope::KeywordControl;
                    } else if (MatchesWord(word, {L"class",     L"struct",       L"union",         L"enum",
                                                  L"template",  L"typename",     L"namespace",     L"using",
                                                  L"public",    L"private",      L"protected",     L"virtual",
                                                  L"override",  L"final",        L"explicit",      L"friend",
                                                  L"constexpr", L"consteval",    L"constinit",     L"inline",
                                                  L"static",    L"const",        L"volatile",      L"mutable",
                                                  L"sizeof",    L"new",          L"delete",        L"operator",
                                                  L"concept",   L"requires",     L"export",        L"import",
                                                  L"module",    L"noexcept",     L"static_assert", L"alignas",
                                                  L"alignof",   L"dynamic_cast", L"static_cast",   L"reinterpret_cast",
                                                  L"const_cast"})) {
                        sc = Scope::Keyword;
                    } else if (MatchesWord(word, {L"void",     L"bool",      L"char",     L"wchar_t",  L"char8_t",
                                                  L"char16_t", L"char32_t",  L"short",    L"int",      L"long",
                                                  L"signed",   L"unsigned",  L"float",    L"double",   L"auto",
                                                  L"size_t",   L"int8_t",    L"int16_t",  L"int32_t",  L"int64_t",
                                                  L"uint8_t",  L"uint16_t",  L"uint32_t", L"uint64_t", L"ptrdiff_t",
                                                  L"intptr_t", L"uintptr_t", L"decltype", L"nullptr_t"})) {
                        sc = Scope::StorageType;
                    } else if (MatchesWord(word, {L"string",    L"wstring",       L"u8string",     L"u16string",
                                                  L"u32string", L"string_view",   L"wstring_view", L"vector",
                                                  L"map",       L"unordered_map", L"set",          L"unordered_set",
                                                  L"array",     L"deque",         L"list",         L"pair",
                                                  L"tuple",     L"unique_ptr",    L"shared_ptr",   L"weak_ptr",
                                                  L"optional",  L"variant",       L"any",          L"function",
                                                  L"cout",      L"cin",           L"cerr",         L"endl"})) {
                        sc = Scope::EntityNameType;
                    } else if (isCall) {
                        sc = Scope::EntityNameFunction;
                    }
                    break;

                case CodeLang::CSharp:
                    if (MatchesWord(word,
                                    {L"if",      L"else",  L"switch", L"case",     L"default", L"for",  L"foreach",
                                     L"while",   L"do",    L"break",  L"continue", L"return",  L"try",  L"catch",
                                     L"finally", L"throw", L"using",  L"await",    L"yield",   L"goto", L"when"})) {
                        sc = Scope::KeywordControl;
                    } else if (MatchesWord(word, {L"abstract", L"as",        L"base",       L"checked",   L"class",
                                                  L"const",    L"delegate",  L"enum",       L"event",     L"explicit",
                                                  L"extern",   L"fixed",     L"implicit",   L"in",        L"interface",
                                                  L"internal", L"is",        L"lock",       L"namespace", L"new",
                                                  L"operator", L"out",       L"override",   L"params",    L"partial",
                                                  L"private",  L"protected", L"public",     L"readonly",  L"ref",
                                                  L"sealed",   L"sizeof",    L"stackalloc", L"static",    L"struct",
                                                  L"typeof",   L"unchecked", L"unsafe",     L"virtual",   L"volatile",
                                                  L"async",    L"record",    L"init",       L"required",  L"var",
                                                  L"get",      L"set",       L"value",      L"with",      L"global",
                                                  L"from",     L"where",     L"select",     L"group",     L"into",
                                                  L"orderby",  L"join",      L"let",        L"on",        L"equals",
                                                  L"by",       L"ascending", L"descending"})) {
                        sc = Scope::Keyword;
                    } else if (MatchesWord(word, {L"bool", L"byte", L"sbyte", L"char", L"decimal", L"double", L"float",
                                                  L"int", L"uint", L"nint", L"nuint", L"long", L"ulong", L"short",
                                                  L"ushort", L"object", L"string", L"void", L"dynamic"})) {
                        sc = Scope::StorageType;
                    } else if (isCall) {
                        sc = Scope::EntityNameFunction;
                    } else if (word[0] >= L'A' && word[0] <= L'Z') {
                        sc = Scope::EntityNameType;
                    }
                    break;

                case CodeLang::Python:
                    if (MatchesWord(word, {L"if",     L"elif",  L"else",  L"for",    L"while",   L"break", L"continue",
                                           L"return", L"yield", L"try",   L"except", L"finally", L"raise", L"with",
                                           L"async",  L"await", L"match", L"case",   L"assert",  L"pass"})) {
                        sc = Scope::KeywordControl;
                    } else if (MatchesWord(word, {L"def", L"class", L"lambda", L"import", L"from", L"as", L"global",
                                                  L"nonlocal", L"del", L"in", L"is", L"and", L"or", L"not"})) {
                        sc = Scope::Keyword;
                    } else if (MatchesWord(word,
                                           {L"print", L"len",    L"range",      L"int",        L"float",     L"str",
                                            L"bool",  L"list",   L"dict",       L"set",        L"tuple",     L"bytes",
                                            L"open",  L"type",   L"isinstance", L"issubclass", L"enumerate", L"zip",
                                            L"map",   L"filter", L"any",        L"all",        L"min",       L"max",
                                            L"sum",   L"abs",    L"super",      L"input"})) {
                        sc = Scope::EntityNameFunction;
                    } else if (isCall) {
                        sc = Scope::EntityNameFunction;
                    }
                    break;

                case CodeLang::JavaScript:
                case CodeLang::TypeScript:
                    if (MatchesWord(word, {L"if", L"else", L"switch", L"case", L"default", L"for", L"while", L"do",
                                           L"break", L"continue", L"return", L"try", L"catch", L"finally", L"throw",
                                           L"await", L"yield"})) {
                        sc = Scope::KeywordControl;
                    } else if (MatchesWord(word, {L"function", L"class",     L"const",     L"let",        L"var",
                                                  L"new",      L"super",     L"extends",   L"implements", L"interface",
                                                  L"type",     L"enum",      L"namespace", L"export",     L"import",
                                                  L"from",     L"as",        L"default",   L"typeof",     L"instanceof",
                                                  L"in",       L"of",        L"void",      L"delete",     L"debugger",
                                                  L"async",    L"static",    L"public",    L"private",    L"protected",
                                                  L"readonly", L"declare",   L"abstract",  L"override",   L"keyof",
                                                  L"infer",    L"satisfies", L"is"})) {
                        sc = Scope::Keyword;
                    } else if (MatchesWord(word, {L"string", L"number", L"boolean", L"any", L"unknown", L"never",
                                                  L"object", L"symbol", L"bigint", L"Array", L"Promise", L"Record",
                                                  L"Map", L"Set", L"Date", L"RegExp", L"Error"})) {
                        sc = Scope::EntityNameType;
                    } else if (isCall) {
                        sc = Scope::EntityNameFunction;
                    } else if (word[0] >= L'A' && word[0] <= L'Z') {
                        sc = Scope::EntityNameType;
                    }
                    break;

                case CodeLang::Rust:
                    if (MatchesWord(word, {L"if", L"else", L"match", L"loop", L"while", L"for", L"in", L"return",
                                           L"break", L"continue", L"await", L"yield"})) {
                        sc = Scope::KeywordControl;
                    } else if (MatchesWord(word,
                                           {L"fn",     L"let",    L"mut",   L"const", L"static", L"struct",
                                            L"enum",   L"trait",  L"impl",  L"type",  L"pub",    L"mod",
                                            L"use",    L"as",     L"crate", L"Self",  L"where",  L"async",
                                            L"unsafe", L"extern", L"ref",   L"move",  L"dyn",    L"macro_rules"})) {
                        sc = Scope::Keyword;
                    } else if (MatchesWord(word, {L"i8",  L"i16",    L"i32",    L"i64",  L"i128", L"isize",
                                                  L"u8",  L"u16",    L"u32",    L"u64",  L"u128", L"usize",
                                                  L"f32", L"f64",    L"bool",   L"char", L"str",  L"String",
                                                  L"Vec", L"Option", L"Result", L"Box",  L"Rc",   L"Arc"})) {
                        sc = Scope::EntityNameType;
                    } else if (MatchesWord(word, {L"Some", L"None", L"Ok", L"Err"})) {
                        sc = Scope::ConstantLanguage;
                    } else if (isCall || (i < n && line[i] == L'!')) {
                        sc = Scope::EntityNameFunction;
                    } else if (word[0] >= L'A' && word[0] <= L'Z') {
                        sc = Scope::EntityNameType;
                    }
                    break;

                case CodeLang::Go:
                    if (MatchesWord(word,
                                    {L"if", L"else", L"switch", L"case", L"default", L"for", L"range", L"return",
                                     L"break", L"continue", L"goto", L"fallthrough", L"select", L"defer", L"go"})) {
                        sc = Scope::KeywordControl;
                    } else if (MatchesWord(word, {L"func", L"package", L"import", L"var", L"const", L"type", L"struct",
                                                  L"interface", L"map", L"chan", L"iota"})) {
                        sc = Scope::Keyword;
                    } else if (MatchesWord(word, {L"int", L"int8", L"int16", L"int32", L"int64", L"uint", L"uint8",
                                                  L"uint16", L"uint32", L"uint64", L"uintptr", L"float32", L"float64",
                                                  L"string", L"bool", L"byte", L"rune", L"error", L"any"})) {
                        sc = Scope::StorageType;
                    } else if (isCall) {
                        sc = Scope::EntityNameFunction;
                    }
                    break;

                case CodeLang::Sql:
                    if (MatchesWord(word, {L"SELECT", L"FROM",  L"WHERE", L"INSERT", L"INTO",     L"UPDATE", L"DELETE",
                                           L"JOIN",   L"LEFT",  L"RIGHT", L"INNER",  L"OUTER",    L"CROSS",  L"ON",
                                           L"GROUP",  L"BY",    L"ORDER", L"HAVING", L"LIMIT",    L"OFFSET", L"CREATE",
                                           L"TABLE",  L"ALTER", L"DROP",  L"AND",    L"OR",       L"NOT",    L"IN",
                                           L"IS",     L"NULL",  L"AS",    L"UNION",  L"DISTINCT", L"CASE",   L"WHEN",
                                           L"THEN",   L"ELSE",  L"END",   L"VALUES", L"VIEW",     L"INDEX",  L"PRIMARY",
                                           L"KEY"},
                                    true)) {
                        sc = Scope::Keyword;
                    } else if (MatchesWord(word,
                                           {L"INT", L"INTEGER", L"VARCHAR", L"TEXT", L"CHAR", L"FLOAT", L"DOUBLE",
                                            L"DATE", L"DATETIME", L"TIMESTAMP", L"BOOLEAN", L"BLOB"},
                                           true)) {
                        sc = Scope::StorageType;
                    } else if (isCall) {
                        sc = Scope::EntityNameFunction;
                    }
                    break;

                case CodeLang::PowerShell:
                    if (MatchesWord(word, {L"if",      L"elseif", L"else",  L"switch",   L"foreach", L"for", L"while",
                                           L"do",      L"until",  L"break", L"continue", L"return",  L"try", L"catch",
                                           L"finally", L"throw",  L"param", L"process",  L"begin",   L"end"},
                                    true)) {
                        sc = Scope::KeywordControl;
                    } else if (MatchesWord(word, {L"function", L"filter", L"class", L"enum", L"using"}, true)) {
                        sc = Scope::Keyword;
                    } else if (word.find(L'-') != std::wstring_view::npos || isCall) {
                        // Verb-Noun pattern e.g. Get-ChildItem, Write-Host
                        sc = Scope::EntityNameFunction;
                    }
                    break;

                case CodeLang::Batch:
                    if (MatchesWord(word,
                                    {L"echo", L"set", L"setlocal", L"endlocal", L"if", L"else", L"for", L"goto",
                                     L"call", L"exit", L"pause", L"start", L"copy", L"del", L"move", L"mkdir", L"rmdir",
                                     L"type"},
                                    true)) {
                        sc = Scope::Keyword;
                    }
                    break;

                case CodeLang::Shell:
                    if (MatchesWord(word, {L"if", L"then", L"elif", L"else", L"fi", L"for", L"in", L"while", L"until",
                                           L"do", L"done", L"case", L"esac", L"return", L"exit"})) {
                        sc = Scope::KeywordControl;
                    } else if (MatchesWord(word, {L"echo", L"export", L"source", L"alias", L"local", L"function"})) {
                        sc = Scope::Keyword;
                    } else if (isCall) {
                        sc = Scope::EntityNameFunction;
                    }
                    break;

                case CodeLang::CMake:
                    if (MatchesWord(word,
                                    {L"cmake_minimum_required", L"project", L"add_executable", L"add_library",
                                     L"target_link_libraries", L"target_include_directories", L"find_package", L"set",
                                     L"if", L"elseif", L"else", L"endif", L"foreach", L"endforeach", L"message"},
                                    true)) {
                        sc = Scope::EntityNameFunction;
                    }
                    break;

                case CodeLang::Docker:
                    if (MatchesWord(word,
                                    {L"FROM", L"RUN", L"CMD", L"LABEL", L"EXPOSE", L"ENV", L"ADD", L"COPY",
                                     L"ENTRYPOINT", L"VOLUME", L"USER", L"WORKDIR", L"ARG"},
                                    true)) {
                        sc = Scope::KeywordControl;
                    }
                    break;

                default:
                    if (isCall) sc = Scope::EntityNameFunction;
                    break;
                }
            }

            runs.push_back({start, i - start, sc});
            continue;
        }

        // Operators and Punctuation
        runs.push_back({i++, 1, Scope::KeywordOperator});
    }

    return runs;
}

// ─────────────────────────────────────────────────────────────────────────────
// Interactive File Explorer Preview Pane Window
// ─────────────────────────────────────────────────────────────────────────────
static const wchar_t* CODE_PREVIEW_WINDOW_CLASS = L"ShellThumbsCodePreviewWindowClass";

struct CodePreviewData {
    std::wstring filePath;
    std::wstring fullText;
    std::vector<std::wstring> lines;
    CodeLang lang{CodeLang::Generic};
    int scrollPos{0};
    int maxScroll{0};
    int lineHeight{18};
    int charWidth{8};
    int gutterWidth{42};
    int visibleLines{0};
    HFONT codeFont{nullptr};
    uint64_t fileSize{0};
};

static void ApplyThemeToWindow(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return;
    static bool s_inApply = false;
    if (s_inApply) return;
    s_inApply = true;

    bool isDark = ShouldUseDarkMode();

    HMODULE hUxTheme = GetModuleHandleW(L"uxtheme.dll");
    if (!hUxTheme) hUxTheme = LoadLibraryW(L"uxtheme.dll");
    if (hUxTheme) {
        typedef INT(WINAPI * fnSetPreferredAppMode)(INT);
        auto pSetMode = (fnSetPreferredAppMode)GetProcAddress(hUxTheme, MAKEINTRESOURCEA(135));
        if (pSetMode) pSetMode(isDark ? 2 /* AllowDark */ : 0 /* Default */);

        typedef BOOL(WINAPI * fnAllowDarkModeForWindow)(HWND, BOOL);
        auto pAllow = (fnAllowDarkModeForWindow)GetProcAddress(hUxTheme, MAKEINTRESOURCEA(133));
        if (pAllow) pAllow(hwnd, isDark);
    }

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
    BOOL darkVal = isDark ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &darkVal, sizeof(darkVal));

    SetWindowTheme(hwnd, isDark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
    s_inApply = false;
}

static LRESULT CALLBACK CodePreviewWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    CodePreviewData* data = (CodePreviewData*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);

    switch (msg) {
    case WM_CREATE: {
        CREATESTRUCTW* cs = (CREATESTRUCTW*)lp;
        data = (CodePreviewData*)cs->lpCreateParams;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)data);

        ApplyThemeToWindow(hwnd);

        DWORD fontFam = ReadCodeRegSetting(L"CodeFontFamily", 0);
        const wchar_t* preferredFont = L"Cascadia Code";
        const wchar_t* fallbackFont = L"Consolas";
        if (fontFam == 1) {
            preferredFont = L"Fira Code";
            fallbackFont = L"Cascadia Code";
        } else if (fontFam == 2) {
            preferredFont = L"Segoe UI Variable Text";
            fallbackFont = L"Segoe UI";
        }

        data->codeFont = CreateFontW(14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                     CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, preferredFont);
        if (!data->codeFont) {
            data->codeFont =
                CreateFontW(14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                            CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, fallbackFont);
        }
        if (!data->codeFont) {
            data->codeFont =
                CreateFontW(14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                            CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");
        }

        HDC hdc = GetDC(hwnd);
        HGDIOBJ old = SelectObject(hdc, data->codeFont);
        TEXTMETRICW tm{};
        GetTextMetricsW(hdc, &tm);
        data->lineHeight = tm.tmHeight + 3;
        data->charWidth = tm.tmAveCharWidth;
        SelectObject(hdc, old);
        ReleaseDC(hwnd, hdc);

        DWORD lineNumSetting = ReadCodeRegSetting(L"CodeLineNumbers", 0);
        if (lineNumSetting == 1) { // Hide line numbers
            data->gutterWidth = 0;
        } else {
            // Dynamic line-number gutter width based on total line digits
            int digits = (int)log10((std::max)(1.0, (double)data->lines.size())) + 1;
            data->gutterWidth = (std::max)(36, digits * data->charWidth + 20);
        }
        return 0;
    }

    case WM_APP + 501: {
        // Live reload code preview on file change
        if (data && !data->filePath.empty()) {
            IStream* stm = nullptr;
            if (SUCCEEDED(SHCreateStreamOnFileEx(data->filePath.c_str(), STGM_READ | STGM_SHARE_DENY_NONE,
                                                 FILE_ATTRIBUTE_NORMAL, FALSE, nullptr, &stm))) {
                STATSTG stat{};
                if (SUCCEEDED(stm->Stat(&stat, STATFLAG_NONAME))) {
                    ULONG sz = (ULONG)stat.cbSize.QuadPart;
                    if (sz > 0) {
                        std::vector<uint8_t> buf(sz);
                        ULONG rd = 0;
                        stm->Read(buf.data(), sz, &rd);
                        if (rd > 0) {
                            std::wstring code = DecodeToWString(buf.data(), rd);
                            if (!code.empty()) {
                                data->fullText = code;
                                data->lines = SplitLines(code);
                                data->fileSize = rd;
                                DWORD lineNumSetting = ReadCodeRegSetting(L"CodeLineNumbers", 0);
                                if (lineNumSetting == 1) {
                                    data->gutterWidth = 0;
                                } else {
                                    int digits = (int)log10((std::max)(1.0, (double)data->lines.size())) + 1;
                                    data->gutterWidth = (std::max)(36, digits * data->charWidth + 20);
                                }
                                RECT rcCl{};
                                GetClientRect(hwnd, &rcCl);
                                int clientH = rcCl.bottom - rcCl.top;
                                data->visibleLines = data->lineHeight > 0 ? (clientH / data->lineHeight) : 1;
                                data->maxScroll = (std::max)(0, (int)data->lines.size() - data->visibleLines);
                                data->scrollPos = (std::min)(data->scrollPos, data->maxScroll);
                                SCROLLINFO si{};
                                si.cbSize = sizeof(si);
                                si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
                                si.nMin = 0;
                                si.nMax = (int)data->lines.size();
                                si.nPage = data->visibleLines;
                                si.nPos = data->scrollPos;
                                SetScrollInfo(hwnd, SB_VERT, &si, TRUE);
                                InvalidateRect(hwnd, nullptr, FALSE);
                            }
                        }
                    }
                }
                stm->Release();
            }
        }
        return 0;
    }

    case WM_THEMECHANGED:
    case WM_SETTINGCHANGE:
        ApplyThemeToWindow(hwnd);
        InvalidateRect(hwnd, nullptr, TRUE);
        return 0;

    case WM_ERASEBKGND:
        return 1; // Double buffering avoids flicker

    case WM_SIZE: {
        if (!data) return 0;
        int clientH = HIWORD(lp);
        data->visibleLines = data->lineHeight > 0 ? (clientH / data->lineHeight) : 1;
        data->maxScroll = (std::max)(0, (int)data->lines.size() - data->visibleLines);
        data->scrollPos = (std::min)(data->scrollPos, data->maxScroll);

        SCROLLINFO si{};
        si.cbSize = sizeof(si);
        si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
        si.nMin = 0;
        si.nMax = (int)data->lines.size();
        si.nPage = data->visibleLines;
        si.nPos = data->scrollPos;
        SetScrollInfo(hwnd, SB_VERT, &si, TRUE);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }

    case WM_VSCROLL: {
        if (!data) return 0;
        int oldPos = data->scrollPos;
        switch (LOWORD(wp)) {
        case SB_LINEUP:
            data->scrollPos = (std::max)(0, data->scrollPos - 1);
            break;
        case SB_LINEDOWN:
            data->scrollPos = (std::min)(data->maxScroll, data->scrollPos + 1);
            break;
        case SB_PAGEUP:
            data->scrollPos = (std::max)(0, data->scrollPos - data->visibleLines);
            break;
        case SB_PAGEDOWN:
            data->scrollPos = (std::min)(data->maxScroll, data->scrollPos + data->visibleLines);
            break;
        case SB_THUMBTRACK: {
            SCROLLINFO si{sizeof(si), SIF_TRACKPOS};
            GetScrollInfo(hwnd, SB_VERT, &si);
            data->scrollPos = (std::clamp)(si.nTrackPos, 0, data->maxScroll);
            break;
        }
        case SB_THUMBPOSITION: {
            data->scrollPos = (std::clamp)((int)(short)HIWORD(wp), 0, data->maxScroll);
            break;
        }
        case SB_TOP:
            data->scrollPos = 0;
            break;
        case SB_BOTTOM:
            data->scrollPos = data->maxScroll;
            break;
        }

        if (data->scrollPos != oldPos) {
            SetScrollPos(hwnd, SB_VERT, data->scrollPos, TRUE);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }

    case WM_MOUSEWHEEL: {
        if (!data) return 0;
        short delta = GET_WHEEL_DELTA_WPARAM(wp);
        int linesToScroll = 3;
        int oldPos = data->scrollPos;
        if (delta > 0) {
            data->scrollPos = (std::max)(0, data->scrollPos - linesToScroll);
        } else {
            data->scrollPos = (std::min)(data->maxScroll, data->scrollPos + linesToScroll);
        }
        if (data->scrollPos != oldPos) {
            SetScrollPos(hwnd, SB_VERT, data->scrollPos, TRUE);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }

    case WM_KEYDOWN: {
        if (!data) return 0;
        int oldPos = data->scrollPos;
        switch (wp) {
        case VK_UP:
            data->scrollPos = (std::max)(0, data->scrollPos - 1);
            break;
        case VK_DOWN:
            data->scrollPos = (std::min)(data->maxScroll, data->scrollPos + 1);
            break;
        case VK_PRIOR:
            data->scrollPos = (std::max)(0, data->scrollPos - data->visibleLines);
            break;
        case VK_NEXT:
            data->scrollPos = (std::min)(data->maxScroll, data->scrollPos + data->visibleLines);
            break;
        case VK_HOME:
            data->scrollPos = 0;
            break;
        case VK_END:
            data->scrollPos = data->maxScroll;
            break;
        }
        if (data->scrollPos != oldPos) {
            SetScrollPos(hwnd, SB_VERT, data->scrollPos, TRUE);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }

    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        if (!data) {
            EndPaint(hwnd, &ps);
            return 0;
        }

        RECT rcClient{};
        GetClientRect(hwnd, &rcClient);
        int w = rcClient.right - rcClient.left;
        int h = rcClient.bottom - rcClient.top;
        if (w <= 0 || h <= 0) {
            EndPaint(hwnd, &ps);
            return 0;
        }

        bool dark = ShouldUseDarkMode();
        CodeTheme th = GetTheme(dark);

        // Double buffer
        HDC memDc = CreateCompatibleDC(hdc);
        HBITMAP memBmp = CreateCompatibleBitmap(hdc, w, h);
        HGDIOBJ oldMemBmp = SelectObject(memDc, memBmp);

        // 1. Full Editor Background
        RECT rcCodeArea{0, 0, w, h};
        HBRUSH bgBrush = CreateSolidBrush(th.bg);
        FillRect(memDc, &rcCodeArea, bgBrush);
        DeleteObject(bgBrush);

        // 2. Gutter Background & Divider
        if (data->gutterWidth > 0) {
            RECT rcGutter{0, 0, data->gutterWidth, h};
            HBRUSH gutterBrush = CreateSolidBrush(th.gutterBg);
            FillRect(memDc, &rcGutter, gutterBrush);
            DeleteObject(gutterBrush);

            HPEN gutterLinePen = CreatePen(PS_SOLID, 1, th.gutterBorder);
            HGDIOBJ oldPen = SelectObject(memDc, gutterLinePen);
            MoveToEx(memDc, data->gutterWidth, 0, nullptr);
            LineTo(memDc, data->gutterWidth, h);
            SelectObject(memDc, oldPen);
            DeleteObject(gutterLinePen);
        }

        // 4. Render visible lines
        HGDIOBJ oldFont = SelectObject(memDc, data->codeFont);
        SetBkMode(memDc, TRANSPARENT);
        int totalLines = (int)data->lines.size();
        int startLine = data->scrollPos;
        int endLine = (std::min)(totalLines, startLine + data->visibleLines + 2);

        // Compute block state up to startLine
        LineLexState state{};
        for (int k = 0; k < startLine; ++k) {
            TokenizeLine(data->lines[k], data->lang, state);
        }

        for (int lineIdx = startLine; lineIdx < endLine; ++lineIdx) {
            int y = (lineIdx - startLine) * data->lineHeight;
            if (y >= h) break;

            // Line number
            if (data->gutterWidth > 0) {
                wchar_t numBuf[16];
                swprintf_s(numBuf, L"%d", lineIdx + 1);
                SetTextColor(memDc, th.gutterText);
                RECT rcNum{0, y, data->gutterWidth - 8, y + data->lineHeight};
                DrawTextW(memDc, numBuf, -1, &rcNum, DT_RIGHT | DT_SINGLELINE | DT_VCENTER);
            }

            // Tokens
            const std::wstring& line = data->lines[lineIdx];
            std::vector<TokenRun> runs = TokenizeLine(line, data->lang, state);

            int curX = (data->gutterWidth > 0) ? (data->gutterWidth + 10) : 12;
            for (const auto& run : runs) {
                if (curX >= w) break;
                std::wstring token = line.substr(run.startCol, run.length);
                SetTextColor(memDc, GetTokenColor(run.scope, th));
                RECT rcToken{curX, y, w, y + data->lineHeight};
                ExtTextOutW(memDc, curX, y, ETO_CLIPPED, &rcToken, token.c_str(), (UINT)token.size(), nullptr);

                SIZE sz{};
                GetTextExtentPoint32W(memDc, token.c_str(), (int)token.size(), &sz);
                curX += sz.cx;
            }
        }

        // Blit to screen
        BitBlt(hdc, 0, 0, w, h, memDc, 0, 0, SRCCOPY);

        SelectObject(memDc, oldFont);
        SelectObject(memDc, oldMemBmp);
        DeleteObject(memBmp);
        DeleteDC(memDc);

        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_NCDESTROY: {
        if (data) {
            if (data->codeFont) DeleteObject(data->codeFont);
            delete data;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

static void RegisterCodePreviewWindowClass() {
    static bool s_registered = false;
    if (s_registered) return;

    HINSTANCE hInst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{sizeof(wc)};
    if (!GetClassInfoExW(hInst, CODE_PREVIEW_WINDOW_CLASS, &wc)) {
        wc.lpfnWndProc = CodePreviewWndProc;
        wc.hInstance = hInst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = nullptr;
        wc.lpszClassName = CODE_PREVIEW_WINDOW_CLASS;
        wc.style = CS_HREDRAW | CS_VREDRAW;
        RegisterClassExW(&wc);
    }
    s_registered = true;
}

static HRESULT RenderCodeCommonToWindow(const std::wstring& code, LPCWSTR filePath, uint64_t fileSize,
                                        HWND parentHwnd) {
    if (!IsWindow(parentHwnd)) return E_INVALIDARG;

    RegisterCodePreviewWindowClass();

    // Destroy existing child windows in parent if any
    HWND existing = GetWindow(parentHwnd, GW_CHILD);
    while (existing) {
        HWND next = GetWindow(existing, GW_HWNDNEXT);
        DestroyWindow(existing);
        existing = next;
    }

    RECT rc{};
    GetClientRect(parentHwnd, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w <= 0) w = 400;
    if (h <= 0) h = 400;

    auto* data = new (std::nothrow) CodePreviewData();
    if (!data) return E_OUTOFMEMORY;

    data->filePath = filePath ? filePath : L"";
    data->fullText = code;
    data->lines = SplitLines(code);
    data->lang = DetectLanguage(filePath);
    data->fileSize = fileSize;

    HWND child = CreateWindowExW(0, CODE_PREVIEW_WINDOW_CLASS, L"",
                                 WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0, w, h,
                                 parentHwnd, nullptr, GetModuleHandleW(nullptr), data);

    if (!child) {
        delete data;
        return HRESULT_FROM_WIN32(GetLastError());
    }

    ApplyThemeToWindow(child);

    ShowWindow(child, SW_SHOW);
    UpdateWindow(child);
    return S_OK;
}

} // namespace

// ─────────────────────────────────────────────────────────────────────────────
// Public API Export Implementations
// ─────────────────────────────────────────────────────────────────────────────

// Thumbnails for code files are disabled per user request
HRESULT RenderCodeStreamToBitmap(IStream*, UINT, UINT, HBITMAP* outBitmap) {
    if (outBitmap) *outBitmap = nullptr;
    return E_NOTIMPL;
}

HRESULT RenderCodeToBitmap(LPCWSTR, UINT, UINT, HBITMAP* outBitmap) {
    if (outBitmap) *outBitmap = nullptr;
    return E_NOTIMPL;
}

HRESULT RenderCodeStreamToWindow(IStream* stream, HWND parentHwnd) {
    std::vector<uint8_t> data;
    if (!ReadStreamBytes(stream, data)) return E_FAIL;
    std::wstring code = DecodeToWString(data.data(), data.size());
    STATSTG stat{};
    LPCWSTR path = nullptr;
    uint64_t sz = data.size();
    if (SUCCEEDED(stream->Stat(&stat, STATFLAG_DEFAULT)) && stat.pwcsName) {
        path = stat.pwcsName;
        sz = stat.cbSize.QuadPart;
    }
    HRESULT hr = RenderCodeCommonToWindow(code, path, sz, parentHwnd);
    if (stat.pwcsName) CoTaskMemFree(stat.pwcsName);
    return hr;
}

HRESULT RenderCodeToWindow(LPCWSTR filePath, HWND parentHwnd) {
    if (!filePath || !IsWindow(parentHwnd)) return E_INVALIDARG;
    IStream* stream = nullptr;
    HRESULT hr = SHCreateStreamOnFileEx(filePath, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE,
                                        nullptr, &stream);
    if (FAILED(hr)) return hr;
    hr = RenderCodeStreamToWindow(stream, parentHwnd);
    stream->Release();
    return hr;
}

} // namespace ShellThumbs
