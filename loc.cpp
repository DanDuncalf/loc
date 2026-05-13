#include <iostream>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <queue>
#include <atomic>
#include <filesystem>
#include <map>
#include <unordered_map>
#include <unordered_set>
#include <algorithm>
#include <iomanip>
#include <regex>
#include <sstream>
#include <system_error>

#include "src/loc_agent.h"

namespace fs = std::filesystem;

// Constants
constexpr size_t MAX_FILE_SIZE = 100 * 1024 * 1024; // 100MB

// Comment style for a language
struct CommentStyle {
    std::vector<std::string> singleLine;      // e.g., "//", "#"
    std::vector<std::pair<std::string, std::string>> multiLine;  // e.g., {"/*", "*/"}
    bool hasMultiLineStrings = false;         // e.g., Python """ strings
};

// Get comment style for a file extension
CommentStyle getCommentStyle(const std::string& ext) {
    // C-style languages: C, C++, C#, Java, JavaScript, TypeScript, Go, Rust, PHP, Swift, Kotlin, etc.
    if (ext == ".c" || ext == ".cpp" || ext == ".cc" || ext == ".cxx" || ext == ".h" || 
        ext == ".hpp" || ext == ".hh" || ext == ".cs" || ext == ".java" || ext == ".kt" ||
        ext == ".js" || ext == ".jsx" || ext == ".ts" || ext == ".tsx" || ext == ".go" ||
        ext == ".rs" || ext == ".swift" || ext == ".m" || ext == ".mm" || ext == ".php" ||
        ext == ".scala" || ext == ".groovy" || ext == ".dart" || ext == ".v" || ext == ".sv" ||
        ext == ".vhd" || ext == ".vhdl" || ext == ".glsl" || ext == ".hlsl" || ext == ".cg" ||
        ext == ".ino" || ext == ".pde") {
        return {{"//"}, {{"/*", "*/"}}};
    }
    // Shell-style: Python, Ruby, Perl, Shell, YAML, etc.
    if (ext == ".py" || ext == ".pyw" || ext == ".rb" || ext == ".pl" || ext == ".pm" ||
        ext == ".sh" || ext == ".bash" || ext == ".zsh" || ext == ".yml" || ext == ".yaml" ||
        ext == ".r" || ext == ".tcl" || ext == ".cmake" || ext == ".dockerfile" ||
        ext == ".makefile" || ext == ".mk" || ext == ".raku" || ext == ".rakumod" ||
        ext == ".nim" || ext == ".nimble") {
        CommentStyle style = {{"#"}, {}};
        if (ext == ".py" || ext == ".pyw") {
            style.hasMultiLineStrings = true;  // Python has """ strings
            style.multiLine.push_back({"\"\"\"", "\"\"\""});
            style.multiLine.push_back({"'''", "'''"});
        }
        if (ext == ".rb") {
            style.multiLine.push_back({"=begin", "=end"});
        }
        if (ext == ".pl" || ext == ".pm") {
            style.multiLine.push_back({"=pod", "=cut"});
        }
        return style;
    }
    // Lua, SQL, VHDL, Ada, Haskell, Lisp variants
    if (ext == ".lua" || ext == ".sql" || ext == ".ada" || ext == ".adb" || ext == ".ads" ||
        ext == ".prql") {
        CommentStyle style = {{"--"}, {}};
        if (ext == ".lua") {
            style.multiLine.push_back({"--[[", "]]"});
        }
        if (ext == ".sql" || ext == ".ada" || ext == ".adb" || ext == ".ads") {
            style.multiLine.push_back({"/*", "*/"});
        }
        return style;
    }
    // Batch files
    if (ext == ".bat" || ext == ".cmd") {
        return {{"rem", "::"}, {}};
    }
    // PowerShell
    if (ext == ".ps1" || ext == ".psm1" || ext == ".psd1") {
        return {{"#"}, {{"<#", "#>"}}};
    }
    // HTML, XML, SVG
    if (ext == ".html" || ext == ".htm" || ext == ".xml" || ext == ".svg" || ext == ".xhtml" ||
        ext == ".rss" || ext == ".wsdl" || ext == ".xsl" || ext == ".xslt") {
        return {{}, {{"<!--", "-->"}}};
    }
    // CSS and related
    if (ext == ".css" || ext == ".scss" || ext == ".sass" || ext == ".less") {
        return {{}, {{"/*", "*/"}}};
    }
    // Vue and Svelte (use HTML-style comments and/or JS-style)
    if (ext == ".vue" || ext == ".svelte") {
        return {{"//"}, {{"/*", "*/"}, {"<!--", "-->"}}};
    }
    // Haskell, Lua-style
    if (ext == ".hs" || ext == ".lhs") {
        return {{"--"}, {{"{-", "-}"}}};
    }
    // Lisp variants
    if (ext == ".lisp" || ext == ".lsp" || ext == ".scm" || ext == ".ss" || ext == ".rkt" ||
        ext == ".clj" || ext == ".cljs" || ext == ".cljc") {
        return {{";"}, {{"#|", "|#"}}};
    }
    // Erlang, Elixir
    if (ext == ".erl" || ext == ".hrl" || ext == ".ex" || ext == ".exs") {
        return {{"%"}, {}};
    }
    // Fortran
    if (ext == ".f" || ext == ".f90" || ext == ".f95" || ext == ".f03" || ext == ".for" ||
        ext == ".f08" || ext == ".f15") {
        return {{"!"}, {}};
    }
    // MATLAB/Octave vs Objective-C (both use .m)
    // For now, we default to MATLAB style; Objective-C content detection happens in analyzeFile
    if (ext == ".m" || ext == ".oct") {
        return {{"%"}, {{"%{", "}%"}}};
    }
    // Assembly
    if (ext == ".asm" || ext == ".s" || ext == ".S" || ext == ".nasm" || ext == ".masm") {
        return {{";"}, {}};
    }
    // INI, CFG, Properties files
    if (ext == ".ini" || ext == ".cfg" || ext == ".conf" || ext == ".properties" ||
        ext == ".gitignore" || ext == ".env") {
        return {{"#", ";"}, {}};
    }
    // Markdown (minimal support)
    if (ext == ".md" || ext == ".markdown" || ext == ".mdown") {
        return {{}, {}};  // No standard comments, but we can check for HTML comments
    }
    // Dart
    if (ext == ".dart") {
        return {{"//"}, {{"/*", "*/"}}};
    }
    // Gleam
    if (ext == ".gleam") {
        return {{"//"}, {}};
    }
    // VBA, VBScript
    if (ext == ".vba" || ext == ".vbs" || ext == ".bas" || ext == ".frm" || ext == ".cls") {
        return {{"'"}, {}};
    }
    // Visual Basic .NET
    if (ext == ".vb") {
        return {{"'"}, {}};
    }
    // Julia
    if (ext == ".jl") {
        return {{"#"}, {{{"#=", "=#"}}}};
    }
    // ABAP
    if (ext == ".abap") {
        return {{"*"}, {{"\"\"\"", "\"\"\""}}};
    }
    // Zig
    if (ext == ".zig") {
        return {{"//"}, {}};
    }
    // Verse (Unreal Engine 6)
    if (ext == ".verse") {
        return {{"#"}, {}};
    }
    // Mojo (AI development, Python-compatible)
    if (ext == ".mojo" || ext == ".🔥") {
        CommentStyle style = {{"#"}, {}};
        style.hasMultiLineStrings = true;  // Python-style triple quotes
        style.multiLine.push_back({"\"\"\"", "\"\"\""});
        style.multiLine.push_back({"'''", "'''"});
        return style;
    }
    // GDScript (Godot Engine, Python-like)
    if (ext == ".gd") {
        return {{"#"}, {}};
    }
    // Carbon (Google's C++ successor)
    if (ext == ".carbon") {
        return {{"//"}, {{"/*", "*/"}}};
    }
    // Delphi/Object Pascal
    if (ext == ".pas" || ext == ".pp" || ext == ".dpr" || ext == ".lpr" || ext == ".inc") {
        return {{"//"}, {{"(*", "*)"}, {"{", "}"}}};
    }
    // COBOL
    if (ext == ".cob" || ext == ".cbl" || ext == ".cpy" || ext == ".cobol") {
        return {{"*"}, {}};  // COBOL comments start with * in column 7
    }
    // Default: no comment support
    return {{}, {}};
}

// Work item structure
struct WorkItem {
    fs::path filepath;
};

// Result structure with file info
struct FileResult {
    fs::path filepath;
    std::string extension;
    size_t lines = 0;
    size_t codeLines = 0;
    size_t commentLines = 0;
    size_t blankLines = 0;
    size_t functionCount = 0;
    bool success = false;
};

// Per-extension stats within a directory
struct ExtensionStats {
    size_t fileCount = 0;
    size_t totalLines = 0;
    size_t totalCodeLines = 0;
    size_t totalCommentLines = 0;
    size_t totalBlankLines = 0;
    size_t totalFunctions = 0;
};

// Directory tree node
struct DirectoryNode {
    fs::path path;
    std::map<std::string, ExtensionStats> extensions;
    std::map<std::string, std::unique_ptr<DirectoryNode>> subdirs;
    size_t totalFiles = 0;
    size_t totalLines = 0;
    size_t totalCodeLines = 0;
    size_t totalCommentLines = 0;
    size_t totalBlankLines = 0;
    size_t totalFunctions = 0;
};

// Global work queue and synchronization
std::queue<WorkItem> workQueue;
std::mutex queueMutex;
std::condition_variable cv;
std::atomic<bool> done{false};
std::atomic<size_t> activeWorkers{0};

// Results
std::vector<FileResult> fileResults;
std::mutex resultsMutex;

// Command line options
bool showTree = false;
bool showSummary = false;
int maxDepth = -1;  // -1 means unlimited depth

// Search mode options
struct SearchOptions {
    std::string pattern;           // Search regex pattern
    int beforeLines = 0;           // -b#: lines before match
    int afterLines = 0;            // -a#: lines after match
    int blockLevels = 0;           // block#: surrounding brace/paren levels
    bool wholeFunction = false;    // function: return entire function
    bool searchActive = false;     // true if in search mode
    bool agentMode = false;        // --agent: clean output for agents
    bool showLineNumbers = true;   // --no-lines: hide line numbers
    bool showMatchMarker = true;   // --no-marker: hide >>> marker
    bool includeComments = true;   // Include preceding comment blocks
    bool caseSensitive = false;    // --case-sensitive: enable case sensitive search
    bool globMode = false;         // --glob: use glob patterns (* and ?) instead of regex
    bool filesOnly = false;        // --files: print each matching file once
    int contextLines = 0;          // --context [N]: equivalent to -bN -aN
    std::string kind = "auto";     // --kind auto|function|variable|class|text
    std::string role = "all";      // --role all|definition|assignment|read
};
SearchOptions searchOpts;

// Search result for a single match
struct SearchMatch {
    size_t lineNumber;             // 1-based line number
    std::string lineContent;       // The matching line
    std::vector<std::string> contextBefore;  // Lines before (if requested)
    std::vector<std::string> contextAfter;   // Lines after (if requested)
    size_t funcStartLine = 0;      // Function start (if detected)
    size_t funcEndLine = 0;        // Function end (if detected)
};

// Search result for a file
struct SearchFileResult {
    fs::path filepath;
    std::vector<SearchMatch> matches;
};

// Search results
std::vector<SearchFileResult> searchResults;
std::mutex searchResultsMutex;

// Code file extensions (lowercase) - using unordered_set for O(1) lookup
static const std::unordered_set<std::string> codeExtensions = {
    // C/C++
    ".h", ".hpp", ".c", ".cpp", ".cc", ".cxx", ".hh",
    // Python
    ".py", ".pyw", ".pyx", ".pxd",
    // Web
    ".html", ".htm", ".xhtml", ".css", ".scss", ".sass", ".less",
    ".js", ".jsx", ".ts", ".tsx", ".php", ".vue", ".svelte",
    // Java/C#/Other JVM
    ".java", ".kt", ".scala", ".groovy", ".cs", ".vb",
    // Functional
    ".hs", ".lhs", ".ml", ".mli", ".fs", ".fsx", ".elm", ".clj", ".cljs",
    // Systems
    ".rs", ".go", ".swift", ".m", ".mm", ".d", ".nim", ".zig", ".carbon",
    // Scripting
    ".rb", ".pl", ".pm", ".lua", ".r", ".sh", ".bash", ".zsh", ".ps1",
    ".jl", ".groovy", ".mojo", ".🔥",
    // Config/Data
    ".json", ".xml", ".yaml", ".yml", ".toml", ".ini", ".conf",
    // Other languages
    ".sql", ".md", ".tex", ".rkt", ".scm", ".lisp", ".lsp", ".gd",
    ".v", ".sv", ".vhd", ".vhdl", ".ada", ".adb", ".ads",
    ".f", ".f90", ".f95", ".f03", ".for", ".pas", ".pp", ".dpr", ".lpr", ".inc",
    ".asm", ".s", ".S", ".gleam", ".ex", ".exs",
    // Additional languages from request
    ".dart", ".vbs", ".vba", ".bas", ".frm", ".cls", ".abap",
    ".cob", ".cbl", ".cpy", ".cobol", ".oct",
    // Game engines and modern systems
    ".verse", ".gleam"
};





// Check if file has a code extension - O(1) lookup with unordered_set
bool isCodeFile(const fs::path& filepath) {
    std::string ext = filepath.extension().string();
    if (ext.empty()) return false;
    
    // Convert to lowercase
    for (char& c : ext) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    
    return codeExtensions.find(ext) != codeExtensions.end();
}

// Get lowercase extension
std::string getExtension(const fs::path& filepath) {
    std::string ext = filepath.extension().string();
    for (char& c : ext) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return ext;
}

// Check if file is a text file by reading first 4KB and checking for null bytes
bool isTextFile(const fs::path& filepath) {
    std::ifstream file(filepath, std::ios::binary);
    if (!file) return false;
    
    char buffer[4096];
    file.read(buffer, sizeof(buffer));
    std::streamsize bytesRead = file.gcount();
    
    // Check for null bytes (binary file indicator)
    for (std::streamsize i = 0; i < bytesRead; ++i) {
        if (buffer[i] == '\0') {
            return false;
        }
    }
    return true;
}

// Trim whitespace from both ends - returns string_view to avoid copy
std::string_view trimView(std::string_view s) {
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) ++start;
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) --end;
    return s.substr(start, end - start);
}

// Trim whitespace from both ends - returns string (when needed)
std::string trim(std::string_view s) {
    auto view = trimView(s);
    return std::string(view);
}

// Check if trimmed string is empty (without copying)
bool isTrimmedEmpty(std::string_view s) {
    return trimView(s).empty();
}

// Convert string to lowercase
std::string toLower(std::string_view s) {
    std::string result(s);
    for (char& c : result) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return result;
}

bool isValidHumanKind(std::string_view value) {
    std::string normalized = toLower(value);
    return normalized == "auto" || normalized == "function" ||
           normalized == "variable" || normalized == "class" ||
           normalized == "text";
}

bool isValidRoleValue(std::string_view value) {
    std::string normalized = toLower(value);
    return normalized == "all" || normalized == "definition" ||
           normalized == "assignment" || normalized == "read";
}

bool isIgnoredScanDirectory(std::string_view name) {
    std::string normalized = toLower(name);
    static const std::unordered_set<std::string> ignored = {
        ".git", ".hg", ".svn", ".loc", ".vs", ".vscode", ".idea",
        "__pycache__", ".pytest_cache", ".mypy_cache", ".ruff_cache",
        "node_modules", "dist", "build", "out", "bin", "obj", "debug",
        "release", "x64", "x86", "cmakefiles", ".gradle", "target",
        "vendor", "third_party", "external"
    };
    return ignored.find(normalized) != ignored.end();
}

// Check if string starts with prefix (case-sensitive) - using string_view
bool startsWith(std::string_view s, std::string_view prefix) {
    return s.size() >= prefix.size() && s.compare(0, prefix.size(), prefix) == 0;
}

// Check if string starts with prefix (case-insensitive)
bool startsWithIgnoreCase(std::string_view s, std::string_view prefix) {
    if (s.size() < prefix.size()) return false;
    for (size_t i = 0; i < prefix.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(s[i])) != 
            std::tolower(static_cast<unsigned char>(prefix[i]))) {
            return false;
        }
    }
    return true;
}

// Check if string ends with suffix - using string_view
bool endsWith(std::string_view s, std::string_view suffix) {
    return s.size() >= suffix.size() && 
           s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

// Check if a position in a string is inside a string literal (handles escapes)
bool isInsideString(std::string_view line, size_t pos) {
    bool inString = false;
    char stringChar = 0;
    for (size_t i = 0; i < pos && i < line.size(); ++i) {
        if (!inString && (line[i] == '"' || line[i] == '\'')) {
            inString = true;
            stringChar = line[i];
        } else if (inString && line[i] == stringChar) {
            // Check for escaped quote
            if (i == 0 || line[i-1] != '\\') {
                inString = false;
            }
        }
    }
    return inString;
}

// Find first occurrence of marker that is not inside a string
size_t findCommentMarker(std::string_view line, std::string_view marker) {
    size_t pos = 0;
    while (true) {
        pos = line.find(marker, pos);
        if (pos == std::string_view::npos) return std::string_view::npos;
        if (!isInsideString(line, pos)) return pos;
        ++pos;
    }
}

// Check if a line is a comment line and extract the comment text
bool isCommentLine(std::string_view line, const CommentStyle& style, std::string& commentText) {
    std::string_view trimmed = trimView(line);
    
    if (trimmed.empty()) return false;
    
    // Check single-line comments
    for (const auto& marker : style.singleLine) {
        if (startsWithIgnoreCase(trimmed, marker)) {
            auto commentView = trimView(trimmed.substr(marker.length()));
            commentText = std::string(commentView);
            return !commentText.empty();  // Blank comment = only whitespace
        }
    }
    
    // Check multi-line comment start (whole line)
    for (const auto& [start, end] : style.multiLine) {
        if (startsWith(trimmed, start) && endsWith(trimmed, end)) {
            // Single-line multi-line comment like /* comment */
            size_t contentStart = start.length();
            size_t contentLen = trimmed.length() - start.length() - end.length();
            auto commentView = trimView(trimmed.substr(contentStart, contentLen));
            commentText = std::string(commentView);
            return !commentText.empty();
        }
    }
    
    return false;
}

// Check if a line has an inline comment and extract code and comment parts
bool hasInlineComment(std::string_view line, const CommentStyle& style, 
                      std::string& codePart, std::string& commentPart) {
    // Find the first occurrence of a single-line comment marker
    size_t earliestPos = std::string_view::npos;
    std::string_view foundMarker;
    
    for (const auto& marker : style.singleLine) {
        size_t pos = findCommentMarker(line, marker);
        if (pos != std::string_view::npos && pos < earliestPos) {
            earliestPos = pos;
            foundMarker = marker;
        }
    }
    
    if (earliestPos != std::string_view::npos) {
        codePart = std::string(trimView(line.substr(0, earliestPos)));
        commentPart = std::string(trimView(line.substr(earliestPos + foundMarker.length())));
        return !commentPart.empty() && !codePart.empty();  // Both must be non-empty
    }
    
    return false;
}

// Function definition for a language
struct FuncPattern {
    std::regex regex;
    bool skipIfSemicolon;   // Skip if line contains ';'
    bool needBrace;         // Require '{' or allow if ';' present
    
    FuncPattern(const char* pattern, bool skipSemi, bool needB)
        : regex(pattern), skipIfSemicolon(skipSemi), needBrace(needB) {}
};

// Get function patterns for a file extension
const std::vector<FuncPattern>* getFuncPatterns(const std::string& ext) {
    // Function-local static map to ensure thread-safe initialization
    static const std::unordered_map<std::string, std::vector<FuncPattern>> patterns = []() {
        std::unordered_map<std::string, std::vector<FuncPattern>> m;
        
        // C-style languages
        const char* cStylePattern = R"(^\s*(?:\w+[\s*&]+)+\w+\s*\([^)]*\)\s*(?:const\s*)?\{?)";
        for (auto& e : {".c", ".cpp", ".cc", ".cxx", ".h", ".hpp", ".cs", ".java", ".kt", ".m", ".mm"}) {
            m[e] = {FuncPattern(cStylePattern, true, false)};
        }
        
        // JavaScript/TypeScript
        m[".js"] = {FuncPattern(R"(^\s*(?:async\s+)?function\s+\w+\s*\(|\w+\s*:\s*(?:async\s+)?function\s*\(|\w+\s*=\s*(?:async\s+)?[\(\w].*=>)", false, true)};
        m[".jsx"] = m[".js"];
        m[".ts"] = m[".js"];
        m[".tsx"] = m[".js"];
        
        // Python
        m[".py"] = {FuncPattern(R"(^\s*(?:async\s+)?def\s+\w+\s*\()", false, false)};
        m[".pyw"] = m[".py"];
        
        // Go
        m[".go"] = {FuncPattern(R"(^\s*func\s+(?:\([^)]*\)\s*)?\w+\s*\()", false, false)};
        
        // Rust
        m[".rs"] = {FuncPattern(R"(^\s*(?:pub\s+)?fn\s+\w+\s*[\(<])", false, false)};
        
        // Ruby
        m[".rb"] = {FuncPattern(R"(^\s*def\s+\w+)", false, false)};
        
        // PHP
        m[".php"] = {FuncPattern(R"(\bfunction\s+\w+\s*\()", false, false)};
        
        // Swift
        m[".swift"] = {FuncPattern(R"(^\s*func\s+\w+\s*\()", false, false)};
        
        // Lua
        m[".lua"] = {FuncPattern(R"(\bfunction\s+(?:\w+[.:])?\w+\s*\(|\w+\s*=\s*function\s*\()", false, false)};
        
        // Shell scripts
        const char* shellPattern = R"(^\s*(?:function\s+)?\w+\s*\(\s*\)\s*\{?\s*$)";
        m[".sh"] = {FuncPattern(shellPattern, false, false)};
        m[".bash"] = {FuncPattern(shellPattern, false, false)};
        m[".zsh"] = {FuncPattern(shellPattern, false, false)};
        
        // Perl
        const char* perlPattern = R"(^\s*sub\s+\w+)";
        m[".pl"] = {FuncPattern(perlPattern, false, false)};
        m[".pm"] = {FuncPattern(perlPattern, false, false)};
        
        // Haskell
        const char* haskellPattern = R"(^\w+\s*(?:::\s*.+\s*)?=\s*\S)";
        m[".hs"] = {FuncPattern(haskellPattern, false, false)};
        m[".lhs"] = {FuncPattern(haskellPattern, false, false)};
        
        // Lisp variants
        const char* lispPattern = R"(\(\s*defn\s+\w+)";
        m[".lisp"] = {FuncPattern(lispPattern, false, false)};
        m[".lsp"] = {FuncPattern(lispPattern, false, false)};
        m[".scm"] = {FuncPattern(lispPattern, false, false)};
        m[".rkt"] = {FuncPattern(lispPattern, false, false)};
        m[".clj"] = {FuncPattern(lispPattern, false, false)};
        m[".cljs"] = {FuncPattern(lispPattern, false, false)};
        
        // Fortran
        const char* fortranPattern = R"(^\s*(?:recursive\s+)?(?:pure\s+)?(?:elemental\s+)?\w+.*\bfunction\s+\w+\s*\()";
        m[".f90"] = {FuncPattern(fortranPattern, false, false)};
        m[".f95"] = {FuncPattern(fortranPattern, false, false)};
        m[".f03"] = {FuncPattern(fortranPattern, false, false)};
        m[".f08"] = {FuncPattern(fortranPattern, false, false)};
        
        // Erlang/Elixir
        const char* erlangPattern = R"(^\s*\w+\s*\([^)]*\)\s*(?:when\s+[^-]+)?->)";
        m[".erl"] = {FuncPattern(erlangPattern, false, false)};
        m[".hrl"] = {FuncPattern(erlangPattern, false, false)};
        m[".ex"] = {FuncPattern(erlangPattern, false, false)};
        m[".exs"] = {FuncPattern(erlangPattern, false, false)};
        
        // PowerShell
        const char* psPattern = R"(^\s*function\s+\w+|^\s*\w+\s*\{)";
        m[".ps1"] = {FuncPattern(psPattern, false, false)};
        m[".psm1"] = {FuncPattern(psPattern, false, false)};
        
        // Scala
        m[".scala"] = {FuncPattern(R"(^\s*def\s+\w+\s*[\(:])", false, false)};
        
        // Dart
        m[".dart"] = {FuncPattern(R"(^\s*(?:\w+\s+)?\w+\s+\w+\s*\([^)]*\)\s*(?:async\s*)?\{|^\s*\w+\s*\([^)]*\)\s*(?:async\s*)?\{)", false, false)};
        
        // VBA/VBScript
        const char* vbaPattern = R"(^\s*(?:Private\s+|Public\s+|Friend\s+)?(?:Sub|Function|Property\s+(?:Get|Let|Set))\s+\w+)";
        m[".vba"] = {FuncPattern(vbaPattern, false, false)};
        m[".vbs"] = {FuncPattern(vbaPattern, false, false)};
        m[".bas"] = {FuncPattern(vbaPattern, false, false)};
        m[".frm"] = {FuncPattern(vbaPattern, false, false)};
        m[".cls"] = {FuncPattern(vbaPattern, false, false)};
        
        // Visual Basic .NET
        m[".vb"] = {FuncPattern(R"(^\s*(?:Private\s+|Public\s+|Friend\s+|Protected\s+|Internal\s+)?(?:Sub|Function|Property)\s+\w+)", false, false)};
        
        // Julia
        m[".jl"] = {FuncPattern(R"(^\s*function\s+\w+\s*\(|\w+\s*(?:\([^)]*\))?\s*::=|\w+\s*\([^)]*\)\s*=)", false, false)};
        
        // Zig
        m[".zig"] = {FuncPattern(R"(^\s*(?:pub\s+)?fn\s+\w+\s*\()", false, false)};
        
        // GDScript
        m[".gd"] = {FuncPattern(R"(^\s*(?:static\s+)?func\s+\w+\s*\()", false, false)};
        
        // Mojo
        m[".mojo"] = {FuncPattern(R"(^\s*(?:fn|def)\s+\w+\s*\()", false, false)};
        
        // Carbon
        m[".carbon"] = {FuncPattern(R"(^\s*(?:fn|func)\s+\w+\s*\()", false, false)};
        
        // Verse
        m[".verse"] = {FuncPattern(R"(^\s*(?:function|event|on)\s+\w+|\w+\s*:\s*\(\s*\)\s*=>)", false, false)};
        
        // Delphi/Object Pascal
        const char* pascalPattern = R"(^\s*(?:procedure|function)\s+\w+\s*(?:\(|;|:))";
        m[".pas"] = {FuncPattern(pascalPattern, false, false)};
        m[".pp"] = {FuncPattern(pascalPattern, false, false)};
        m[".dpr"] = {FuncPattern(pascalPattern, false, false)};
        m[".lpr"] = {FuncPattern(pascalPattern, false, false)};
        m[".inc"] = {FuncPattern(pascalPattern, false, false)};
        
        // COBOL
        const char* cobolPattern = R"(^\s{6}\w+.*\bSECTION\b|^\s{6}\w+.*\bDIVISION\b)";
        m[".cob"] = {FuncPattern(cobolPattern, false, false)};
        m[".cbl"] = {FuncPattern(cobolPattern, false, false)};
        m[".cpy"] = {FuncPattern(cobolPattern, false, false)};
        m[".cobol"] = {FuncPattern(cobolPattern, false, false)};
        
        return m;
    }();
    
    auto it = patterns.find(ext);
    if (it == patterns.end()) return nullptr;
    return &it->second;
}

// Class definition patterns per extension
const std::vector<FuncPattern>* getClassPatterns(const std::string& ext) {
    static const std::unordered_map<std::string, std::vector<FuncPattern>> patterns = []() {
        std::unordered_map<std::string, std::vector<FuncPattern>> m;
        const char* cStyleClass = R"(^\s*(?:class|struct|enum\s+class|interface)\s+\w+)";
        for (auto& e : {".c", ".cpp", ".cc", ".cxx", ".h", ".hpp", ".cs", ".java", ".kt", ".m", ".mm", ".scala"}) {
            m[e] = {FuncPattern(cStyleClass, false, false)};
        }
        m[".py"] = {FuncPattern(R"(^\s*class\s+\w+)", false, false)};
        m[".pyw"] = m[".py"];
        m[".js"] = {FuncPattern(R"(^\s*class\s+\w+)", false, false)};
        m[".jsx"] = m[".js"];
        m[".ts"] = m[".js"];
        m[".tsx"] = m[".js"];
        m[".go"] = {FuncPattern(R"(^\s*type\s+\w+\s+(?:struct|interface))", false, false)};
        m[".rs"] = {FuncPattern(R"(^\s*(?:pub\s+)?(?:struct|enum|trait|impl)\s+\w+)", false, false)};
        m[".rb"] = {FuncPattern(R"(^\s*class\s+\w+)", false, false)};
        m[".php"] = {FuncPattern(R"(\bclass\s+\w+)", false, false)};
        m[".swift"] = {FuncPattern(R"(^\s*class\s+\w+|^\s*struct\s+\w+|^\s*enum\s+\w+|^\s*protocol\s+\w+)", false, false)};
        return m;
    }();
    auto it = patterns.find(ext);
    if (it == patterns.end()) return nullptr;
    return &it->second;
}

// Variable definition patterns per extension
const std::vector<FuncPattern>* getVariablePatterns(const std::string& ext) {
    static const std::unordered_map<std::string, std::vector<FuncPattern>> patterns = []() {
        std::unordered_map<std::string, std::vector<FuncPattern>> m;
        const char* cStyleVar = R"(^\s*(?:const\s+)?(?:[\w:\*&<>\t ]+)[\t ]+\w+[\t ]*[=;])";
        for (auto& e : {".c", ".cpp", ".cc", ".cxx", ".h", ".hpp", ".cs", ".java", ".kt", ".m", ".mm", ".scala"}) {
            m[e] = {FuncPattern(cStyleVar, false, false)};
        }
        m[".py"] = {FuncPattern(R"(^\s*\w+\s*=)", false, false)};
        m[".pyw"] = m[".py"];
        m[".js"] = {FuncPattern(R"(^\s*(?:let|const|var)\s+\w+)", false, false)};
        m[".jsx"] = m[".js"];
        m[".ts"] = m[".js"];
        m[".tsx"] = m[".js"];
        m[".go"] = {FuncPattern(R"(^\s*\w+\s*:=)", false, false)};
        m[".rs"] = {FuncPattern(R"(^\s*let\s+(?:mut\s+)?\w+)", false, false)};
        m[".rb"] = {FuncPattern(R"(^\s*@?\w+\s*=)", false, false)};
        m[".php"] = {FuncPattern(R"(^\s*\$\w+)", false, false)};
        m[".swift"] = {FuncPattern(R"(^\s*(?:let|var)\s+\w+)", false, false)};
        return m;
    }();
    auto it = patterns.find(ext);
    if (it == patterns.end()) return nullptr;
    return &it->second;
}

bool matchesKindFilter(const std::string& line, const std::string& ext, const std::string& kind) {
    if (kind == "auto" || kind == "text" || kind.empty()) return true;
    const std::vector<FuncPattern>* patterns = nullptr;
    if (kind == "function") patterns = getFuncPatterns(ext);
    else if (kind == "class") patterns = getClassPatterns(ext);
    else if (kind == "variable") patterns = getVariablePatterns(ext);
    if (!patterns) return true; // unknown kind -> no filter
    for (const auto& pat : *patterns) {
        if (std::regex_search(line, pat.regex)) {
            if (pat.skipIfSemicolon && line.find(';') != std::string::npos) continue;
            if (pat.needBrace && line.find('{') == std::string::npos &&
                line.find(';') != std::string::npos) continue;
            return true;
        }
    }
    return false;
}

// Role classification patterns
// Returns: "definition", "assignment", "read", or "unknown"
std::string classifyLineRole(const std::string& line, const std::string& ext) {
    // Definition patterns
    auto matchDef = [&]() -> bool {
        // Function/class/struct definitions
        // C-like: return_type name(params) or class/struct/enum
        std::regex defPatterns[] = {
            // Function definitions
            std::regex(R"re(^\s*(?:static\s+|virtual\s+|inline\s+|explicit\s+|friend\s+)*(?:\w+[\s*&:<>~]+)+\w+\s*\([^)]*\)\s*(?:const\s*|override\s*|final\s*|noexcept\s*)*\s*(?:\{|;))re", std::regex::ECMAScript),
            // Class/struct/enum/interface/namespace/template declarations
            std::regex(R"re(^\s*(?:template\s*<[^>]*>\s*)?(?:class|struct|enum|interface|namespace)\s+\w+)re", std::regex::ECMAScript),
            // Type aliases
            std::regex(R"(^\s*(?:using|typedef)\s+)", std::regex::ECMAScript),
        };
        for (const auto& re : defPatterns) {
            if (std::regex_search(line, re)) return true;
        }
        // Python-style
        if (ext == ".py" || ext == ".pyw") {
            static std::regex pyDef(R"(^\s*def\s+\w+|^\s*class\s+\w+|^\s*@\w+)", std::regex::ECMAScript);
            if (std::regex_search(line, pyDef)) return true;
        }
        // JavaScript/TypeScript
        if (ext == ".js" || ext == ".jsx" || ext == ".ts" || ext == ".tsx") {
            static std::regex jsDef(R"re(^\s*(?:function\s+\w+|class\s+\w+|const\s+\w+\s*=|let\s+\w+\s*=|var\s+\w+\s*=))re", std::regex::ECMAScript);
            if (std::regex_search(line, jsDef)) return true;
        }
        // Go
        if (ext == ".go") {
            static std::regex goDef(R"re(^\s*func\s+\w+|^\s*type\s+\w+\s+(?:struct|interface)|^\s*var\s+\w+\s*=|^\s*const\s+\w+\s*=)re", std::regex::ECMAScript);
            if (std::regex_search(line, goDef)) return true;
        }
        // Rust
        if (ext == ".rs") {
            static std::regex rsDef(R"re(^\s*(?:pub\s+)?(?:fn\s+\w+|struct\s+\w+|enum\s+\w+|trait\s+\w+|type\s+\w+|let\s+(?:mut\s+)?\w+\s*=))re", std::regex::ECMAScript);
            if (std::regex_search(line, rsDef)) return true;
        }
        // Ruby
        if (ext == ".rb") {
            static std::regex rbDef(R"(^\s*def\s+\w+|^\s*class\s+\w+|^\s*module\s+\w+)", std::regex::ECMAScript);
            if (std::regex_search(line, rbDef)) return true;
        }
        // PHP
        if (ext == ".php") {
            static std::regex phpDef(R"(\bfunction\s+\w+|\bclass\s+\w+|\$\w+\s*=)", std::regex::ECMAScript);
            if (std::regex_search(line, phpDef)) return true;
        }
        // Swift
        if (ext == ".swift") {
            static std::regex swiftDef(R"re(^\s*(?:func\s+\w+|class\s+\w+|struct\s+\w+|enum\s+\w+|let\s+\w+\s*=|var\s+\w+\s*=))re", std::regex::ECMAScript);
            if (std::regex_search(line, swiftDef)) return true;
        }
        return false;
    };
    
    // Check definition first
    if (matchDef()) return "definition";
    
    // Assignment patterns
    if (line.find('=') != std::string::npos && line.find("==") == std::string::npos) {
        // Check for assignment-like operators: =, +=, -=, *=, /=, %=, &=, |=, ^=, <<=, >>=, :=
        static std::regex assignOp(R"re([^=!<>]=[^=]|[\+\-*/%&|^]=|<<=|>>=|:=)re", std::regex::ECMAScript);
        if (std::regex_search(line, assignOp)) return "assignment";
    }
    
    // Fallback: it's a read usage
    return "read";
}

// Find matching brace/paren positions for block extraction
struct BlockRange {
    size_t startLine;
    size_t startCol;
    size_t endLine;
    size_t endCol;
    bool found;
};

// Find the surrounding block (parentheses or braces) around a position
BlockRange findSurroundingBlock(const std::vector<std::string>& lines, size_t lineIdx, size_t colIdx, 
                                 int levels, const std::string& ext) {
    BlockRange result = {lineIdx, colIdx, lineIdx, colIdx, false};
    if (levels <= 0 || lines.empty()) return result;
    
    char openBrace = '{', closeBrace = '}';
    char openParen = '(', closeParen = ')';
    
    // Lisp-style languages use parens for blocks
    if (ext == ".lisp" || ext == ".lsp" || ext == ".scm" || ext == ".rkt" ||
        ext == ".clj" || ext == ".cljs" || ext == ".cljc") {
        openBrace = '('; closeBrace = ')';
        openParen = '['; closeParen = ']';
    }
    
    // Find the starting position (look backward for open brace/paren)
    size_t currentLevel = 0;
    size_t targetLevel = levels;
    bool foundStart = false;
    
    // Search backward from current position
    for (int i = static_cast<int>(lineIdx); i >= 0 && !foundStart; --i) {
        const std::string& line = lines[i];
        int startCol = (i == static_cast<int>(lineIdx)) ? static_cast<int>(colIdx) : static_cast<int>(line.length()) - 1;
        
        for (int j = startCol; j >= 0; --j) {
            char c = line[j];
            if (c == closeBrace || c == closeParen) {
                currentLevel++;
            } else if (c == openBrace || c == openParen) {
                if (currentLevel == 0) {
                    targetLevel--;
                    if (targetLevel == 0) {
                        result.startLine = i;
                        result.startCol = j;
                        foundStart = true;
                        break;
                    }
                } else {
                    currentLevel--;
                }
            }
        }
    }
    
    if (!foundStart) return result;
    
    // Search forward for matching close
    currentLevel = 0;
    bool foundEnd = false;
    for (size_t i = result.startLine; i < lines.size() && !foundEnd; ++i) {
        const std::string& line = lines[i];
        size_t startCol = (i == result.startLine) ? result.startCol : 0;
        
        for (size_t j = startCol; j < line.length(); ++j) {
            char c = line[j];
            if (c == openBrace || c == openParen) {
                currentLevel++;
            } else if (c == closeBrace || c == closeParen) {
                currentLevel--;
                if (currentLevel == 0) {
                    result.endLine = i;
                    result.endCol = j;
                    foundEnd = true;
                    break;
                }
            }
        }
    }
    
    result.found = foundEnd;
    return result;
}

// Find function boundaries around a given line
struct FunctionRange {
    size_t startLine;
    size_t endLine;
    bool found;
};

FunctionRange findFunctionRange(const std::vector<std::string>& lines, size_t lineIdx, const std::string& ext) {
    FunctionRange result = {0, lines.size() - 1, false};
    if (lines.empty()) return result;
    
    // Get the function pattern for this extension
    const auto* patterns = getFuncPatterns(ext);
    std::regex funcPattern;
    bool hasPattern = false;
    
    if (patterns && !patterns->empty()) {
        funcPattern = patterns->front().regex;
        hasPattern = true;
    }
    
    result.found = true;
    
    // Search backward for function start
    for (int i = static_cast<int>(lineIdx); i >= 0; --i) {
        const std::string& trimmed = trim(lines[i]);
        if (trimmed.empty()) continue;
        
        // Check if this looks like a function start
        if (hasPattern && std::regex_search(lines[i], funcPattern)) {
            result.startLine = i;
            break;
        }
        // Fallback: common patterns
        if (trimmed.find("def ") == 0 ||
            trimmed.find("function ") == 0 ||
            trimmed.find("func ") == 0 ||
            trimmed.find("fn ") == 0 ||
            (trimmed.find('(') != std::string::npos && trimmed.find(')') != std::string::npos &&
             (trimmed.find('{') != std::string::npos || trimmed.find("->") != std::string::npos))) {
            result.startLine = i;
            break;
        }
    }
    
    // Search forward for function end
    for (size_t i = lineIdx + 1; i < lines.size(); ++i) {
        const std::string& trimmed = trim(lines[i]);
        
        // Check for next function start
        if (hasPattern && std::regex_search(lines[i], funcPattern)) {
            result.endLine = i - 1;
            return result;
        }
        // Check for closing brace at start of line
        if (!trimmed.empty() && trimmed[0] == '}') {
            result.endLine = i;
            return result;
        }
        // Fallback: blank line after code might indicate function end
        if (i > lineIdx + 1 && trimmed.empty()) {
            // Look ahead - if we see another function-like start, this is the end
            for (size_t j = i + 1; j < std::min(i + 5, lines.size()); ++j) {
                const std::string& next = trim(lines[j]);
                if (next.find("def ") == 0 ||
                    next.find("function ") == 0 ||
                    next.find("func ") == 0 ||
                    next.find("fn ") == 0) {
                    result.endLine = i;
                    return result;
                }
            }
        }
    }
    
    result.endLine = lines.size() - 1;
    return result;
}

// Convert glob pattern to regex pattern
// * matches any sequence of characters
// ? matches any single character
std::string globToRegex(const std::string& glob) {
    std::string regex;
    regex.reserve(glob.size() * 2);
    
    for (char c : glob) {
        switch (c) {
            case '*':
                regex += ".*";  // * in glob = any chars in regex
                break;
            case '?':
                regex += ".";   // ? in glob = single char in regex
                break;
            case '.':
            case '+':
            case '(': 
            case ')':
            case '[':
            case ']':
            case '{':
            case '}':
            case '\\':
            case '^':
            case '$':
            case '|':
                // Escape regex special chars
                regex += '\\';
                regex += c;
                break;
            default:
                regex += c;
        }
    }
    
    return regex;
}

// Search for pattern in a file
SearchFileResult searchInFile(const fs::path& filepath) {
    SearchFileResult result;
    result.filepath = filepath;
    
    std::ifstream file(filepath);
    if (!file) return result;
    
    // Get file size
    file.seekg(0, std::ios::end);
    auto fileSize = file.tellg();
    file.seekg(0, std::ios::beg);
    
    if (fileSize > static_cast<std::streamoff>(MAX_FILE_SIZE)) {
        return result;  // Skip large files
    }
    
    std::string ext = getExtension(filepath);
    std::vector<std::string> lines;
    std::string line;
    
    while (std::getline(file, line)) {
        lines.push_back(line);
    }
    
    if (lines.empty()) return result;
    
    // Compile search regex
    std::regex searchRegex;
    try {
        std::string pattern = searchOpts.globMode ? globToRegex(searchOpts.pattern) : searchOpts.pattern;
        auto flags = std::regex::ECMAScript;
        if (!searchOpts.caseSensitive) {
            flags |= std::regex::icase;  // Case insensitive by default
        }
        searchRegex = std::regex(pattern, flags);
    } catch (const std::regex_error&) {
        return result;  // Invalid regex
    }
    
    // Search each line
    for (size_t i = 0; i < lines.size(); ++i) {
        if (std::regex_search(lines[i], searchRegex)) {
            if (!matchesKindFilter(lines[i], ext, searchOpts.kind)) {
                continue;
            }
            // Role filtering
            if (searchOpts.role != "all") {
                std::string lineRole = classifyLineRole(lines[i], ext);
                if ((searchOpts.role == "definition" && lineRole != "definition") ||
                    (searchOpts.role == "assignment" && lineRole != "assignment") ||
                    (searchOpts.role == "read" && lineRole != "read")) {
                    continue;
                }
            }
            SearchMatch match;
            match.lineNumber = i + 1;  // 1-based
            match.lineContent = lines[i];
            
            // Extract context before
            if (searchOpts.beforeLines > 0) {
                for (int j = static_cast<int>(i) - searchOpts.beforeLines; j < static_cast<int>(i); ++j) {
                    if (j >= 0) {
                        match.contextBefore.push_back(lines[j]);
                    }
                }
            }
            
            // Extract context after
            if (searchOpts.afterLines > 0) {
                for (size_t j = i + 1; j <= i + searchOpts.afterLines && j < lines.size(); ++j) {
                    match.contextAfter.push_back(lines[j]);
                }
            }
            
            // Find function range if requested
            if (searchOpts.wholeFunction) {
                auto funcRange = findFunctionRange(lines, i, ext);
                if (funcRange.found) {
                    match.funcStartLine = funcRange.startLine;
                    match.funcEndLine = funcRange.endLine;
                }
            }
            
            // Find block range if requested
            if (searchOpts.blockLevels > 0) {
                size_t col = lines[i].find(searchOpts.pattern);
                if (col == std::string::npos) col = 0;
                auto blockRange = findSurroundingBlock(lines, i, col, searchOpts.blockLevels, ext);
                if (blockRange.found) {
                    match.funcStartLine = blockRange.startLine;
                    match.funcEndLine = blockRange.endLine;
                }
            }
            
            result.matches.push_back(match);
        }
    }
    
    return result;
}

// Count functions in a file based on extension - DRY: single loop with pattern lookup
size_t countFunctions(const std::vector<std::string>& lines, const std::string& ext) {
    size_t count = 0;
    
    const auto* patterns = getFuncPatterns(ext);
    if (!patterns) return 0;
    
    // Single loop through all lines
    for (const auto& line : lines) {
        for (const auto& pat : *patterns) {
            if (std::regex_search(line, pat.regex)) {
                // Apply additional filters
                if (pat.skipIfSemicolon && line.find(';') != std::string::npos) {
                    continue;  // Skip declarations (ends with ;)
                }
                if (pat.needBrace && line.find('{') == std::string::npos && 
                    line.find(';') != std::string::npos) {
                    continue;  // Skip if has semicolon but no brace
                }
                ++count;
                break;  // Only count once per line
            }
        }
    }
    
    return count;
}

// Analyze a file: count lines, comments, blanks, functions
FileResult analyzeFile(const fs::path& filepath) {
    FileResult result;
    result.filepath = filepath;
    result.extension = getExtension(filepath);
    

    
    // Check file size before opening
    try {
        auto fileSize = fs::file_size(filepath);
        if (fileSize > MAX_FILE_SIZE) {
            result.success = false;
            return result;  // Skip files > 100MB
        }
    } catch (...) {
        result.success = false;
        return result;
    }
    
    std::ifstream file(filepath);
    if (!file) {
        result.success = false;
        return result;
    }
    
    CommentStyle style = getCommentStyle(result.extension);
    
    // Detect Objective-C vs MATLAB for .m files by checking content
    if (result.extension == ".m") {
        // Peek at first few lines to detect Objective-C
        std::string sample;
        for (int i = 0; i < 20 && std::getline(file, sample); ++i) {
            std::string lowerSample = toLower(sample);
            if (lowerSample.find("#import") != std::string::npos ||
                lowerSample.find("@interface") != std::string::npos ||
                lowerSample.find("@implementation") != std::string::npos ||
                lowerSample.find("@end") != std::string::npos ||
                lowerSample.find("//") != std::string::npos) {
                // This is likely Objective-C, use C-style comments
                style.singleLine = {"//"};
                style.multiLine = {{"/*", "*/"}};
                break;
            }
        }
        // Reset file position
        file.clear();
        file.seekg(0, std::ios::beg);
    }
    
    std::vector<std::string> allLines;
    std::string line;
    bool inMultiLineComment = false;
    std::string multiLineEndMarker;
    
    while (std::getline(file, line)) {
        ++result.lines;
        allLines.push_back(line);
        
        // Check for blank line using string_view (no copy)
        if (isTrimmedEmpty(line)) {
            ++result.blankLines;
            continue;
        }
        
        // Handle multi-line comments
        if (inMultiLineComment) {
            size_t endPos = line.find(multiLineEndMarker);
            if (endPos != std::string::npos) {
                // End of multi-line comment found
                std::string_view afterEnd = trimView(std::string_view(line).substr(endPos + multiLineEndMarker.length()));
                
                if (!isTrimmedEmpty(line.substr(0, endPos)) || !afterEnd.empty()) {
                    ++result.commentLines;  // Non-blank comment
                }
                inMultiLineComment = false;
                
                // Check if there's code after the comment ends
                if (!afterEnd.empty()) {
                    ++result.codeLines;
                }
            } else {
                // Still inside multi-line comment
                ++result.commentLines;
            }
            continue;
        }
        
        // Check for start of multi-line comment
        bool foundMultiLineStart = false;
        for (const auto& [start, end] : style.multiLine) {
            size_t startPos = findCommentMarker(line, start);
            if (startPos != std::string::npos) {
                std::string_view beforeComment = trimView(std::string_view(line).substr(0, startPos));
                std::string_view afterStart = std::string_view(line).substr(startPos + start.length());
                size_t endPos = afterStart.find(end);
                
                if (endPos != std::string::npos) {
                    // Single-line multi-line comment: /* comment */
                    std::string_view commentContent = trimView(afterStart.substr(0, endPos));
                    std::string_view afterEnd = trimView(afterStart.substr(endPos + end.length()));
                    
                    if (!commentContent.empty()) {
                        ++result.commentLines;
                    }
                    
                    if (!beforeComment.empty() || !afterEnd.empty()) {
                        ++result.codeLines;
                    }
                } else {
                    // Start of actual multi-line comment
                    inMultiLineComment = true;
                    multiLineEndMarker = end;
                    
                    if (!beforeComment.empty()) {
                        ++result.codeLines;
                    }
                    
                    // Check if content after start is non-blank
                    if (!isTrimmedEmpty(afterStart)) {
                        ++result.commentLines;
                    }
                }
                foundMultiLineStart = true;
                break;
            }
        }
        
        if (foundMultiLineStart) {
            continue;
        }
        
        // Check for inline comments (code + comment on same line)
        std::string codePart, commentPart;
        if (hasInlineComment(line, style, codePart, commentPart)) {
            ++result.codeLines;
            ++result.commentLines;
            continue;
        }
        
        // Check for full-line comments
        std::string commentText;
        if (isCommentLine(line, style, commentText)) {
            ++result.commentLines;
        } else {
            ++result.codeLines;
        }
    }
    
    // Count functions
    result.functionCount = countFunctions(allLines, result.extension);
    result.success = true;
    
    return result;
}

// Worker thread function
void workerThread() {
    while (true) {
        WorkItem item;
        
        {
            std::unique_lock<std::mutex> lock(queueMutex);
            cv.wait(lock, []() { return !workQueue.empty() || done.load(); });
            
            if (workQueue.empty() && done.load()) {
                break;
            }
            
            if (!workQueue.empty()) {
                item = workQueue.front();
                workQueue.pop();
                activeWorkers++;
            } else {
                continue;
            }
        }
        
        // Process the file
        FileResult result = analyzeFile(item.filepath);
        
        {
            std::lock_guard<std::mutex> lock(resultsMutex);
            fileResults.push_back(result);
        }
        
        activeWorkers--;
    }
}

// Search worker thread function
void searchWorkerThread() {
    while (true) {
        WorkItem item;
        
        {
            std::unique_lock<std::mutex> lock(queueMutex);
            cv.wait(lock, []() { return !workQueue.empty() || done.load(); });
            
            if (workQueue.empty() && done.load()) {
                break;
            }
            
            if (!workQueue.empty()) {
                item = workQueue.front();
                workQueue.pop();
                activeWorkers++;
            } else {
                continue;
            }
        }
        
        // Search in the file
        SearchFileResult result = searchInFile(item.filepath);
        
        if (!result.matches.empty()) {
            std::lock_guard<std::mutex> lock(searchResultsMutex);
            searchResults.push_back(std::move(result));
        }
        
        activeWorkers--;
    }
}

// Build directory tree from results
void buildDirectoryTree(DirectoryNode& root, const fs::path& basePath) {
    for (const auto& result : fileResults) {
        if (!result.success) continue;
        
        // Get relative path from base
        fs::path relPath = fs::relative(result.filepath, basePath);
        fs::path parentPath = relPath.parent_path();
        
        // Navigate/create directory structure
        DirectoryNode* current = &root;
        if (!parentPath.empty()) {
            for (const auto& part : parentPath) {
                std::string partStr = part.string();
                if (current->subdirs.find(partStr) == current->subdirs.end()) {
                    auto newNode = std::make_unique<DirectoryNode>();
                    newNode->path = current->path / part;
                    current->subdirs[partStr] = std::move(newNode);
                }
                current = current->subdirs[partStr].get();
            }
        }
        
        // Add file stats to current directory
        current->extensions[result.extension].fileCount++;
        current->extensions[result.extension].totalLines += result.lines;
        current->extensions[result.extension].totalCodeLines += result.codeLines;
        current->extensions[result.extension].totalCommentLines += result.commentLines;
        current->extensions[result.extension].totalBlankLines += result.blankLines;
        current->extensions[result.extension].totalFunctions += result.functionCount;
        current->totalFiles++;
        current->totalLines += result.lines;
        current->totalCodeLines += result.codeLines;
        current->totalCommentLines += result.commentLines;
        current->totalBlankLines += result.blankLines;
        current->totalFunctions += result.functionCount;
    }
}

// Calculate totals for directory tree (bottom-up)
void calculateTotals(DirectoryNode& node) {
    for (auto& [name, subdir] : node.subdirs) {
        calculateTotals(*subdir);
        node.totalFiles += subdir->totalFiles;
        node.totalLines += subdir->totalLines;
        node.totalCodeLines += subdir->totalCodeLines;
        node.totalCommentLines += subdir->totalCommentLines;
        node.totalBlankLines += subdir->totalBlankLines;
        node.totalFunctions += subdir->totalFunctions;
    }
}

// Format number with commas
std::string formatNumber(size_t n) {
    std::string s = std::to_string(n);
    std::string result;
    int count = 0;
    for (int i = static_cast<int>(s.length()) - 1; i >= 0; --i) {
        if (count > 0 && count % 3 == 0) {
            result = ',' + result;
        }
        result = s[i] + result;
        count++;
    }
    return result;
}

// Print directory tree
void printTree(const DirectoryNode& node, const std::string& prefix = "", bool isLast = true) {
    // Print current directory name
    std::string dirName = node.path.filename().empty() ? node.path.string() : node.path.filename().string();
    if (prefix.empty()) {
        std::cout << dirName << std::endl;
    } else {
        std::cout << prefix << (isLast ? "`-- " : "|-- ") << dirName << std::endl;
    }
    
    // Print extensions info for this directory
    std::string extPrefix = prefix + (isLast ? "    " : "|   ");
    
    // Sort extensions by line count
    std::vector<std::pair<std::string, ExtensionStats>> sortedExts(
        node.extensions.begin(), node.extensions.end()
    );
    std::sort(sortedExts.begin(), sortedExts.end(), 
        [](const auto& a, const auto& b) { return a.second.totalLines > b.second.totalLines; });
    
    // Print extensions
    for (size_t i = 0; i < sortedExts.size(); ++i) {
        bool lastExt = (i == sortedExts.size() - 1) && node.subdirs.empty();
        const auto& [ext, stats] = sortedExts[i];
        std::cout << extPrefix << (lastExt ? "`-- " : "|-- ") 
                  << std::left << std::setw(10) << ext 
                  << " Files: " << std::right << std::setw(5) << formatNumber(stats.fileCount)
                  << "  Lines: " << std::setw(8) << formatNumber(stats.totalLines) << std::endl;
    }
    
    // Print subdirectories
    size_t subdirCount = node.subdirs.size();
    size_t idx = 0;
    for (const auto& [name, subdir] : node.subdirs) {
        printTree(*subdir, extPrefix, idx == subdirCount - 1);
        idx++;
    }
}

// Print summary by file type
void printSummary(const fs::path& basePath) {
    std::map<std::string, ExtensionStats> globalStats;
    size_t grandTotalLines = 0;
    
    for (const auto& result : fileResults) {
        if (!result.success) continue;
        globalStats[result.extension].fileCount++;
        globalStats[result.extension].totalLines += result.lines;
        globalStats[result.extension].totalCodeLines += result.codeLines;
        globalStats[result.extension].totalCommentLines += result.commentLines;
        globalStats[result.extension].totalBlankLines += result.blankLines;
        globalStats[result.extension].totalFunctions += result.functionCount;
        grandTotalLines += result.lines;
    }
    
    if (globalStats.empty()) {
        std::cout << "No code files found." << std::endl;
        return;
    }
    
    // Sort by line count
    std::vector<std::pair<std::string, ExtensionStats>> sortedStats(
        globalStats.begin(), globalStats.end()
    );
    std::sort(sortedStats.begin(), sortedStats.end(), 
        [](const auto& a, const auto& b) { return a.second.totalLines > b.second.totalLines; });
    
    std::cout << "\n========================================" << std::endl;
    std::cout << "Summary by File Type" << std::endl;
    std::cout << "========================================" << std::endl;
    std::cout << std::left << std::setw(10) << "Extension" 
              << std::right << std::setw(8) << "Files"
              << std::setw(10) << "Lines"
              << std::setw(8) << "%"
              << std::setw(10) << "Code"
              << std::setw(10) << "Comments"
              << std::setw(8) << "Blank"
              << std::setw(10) << "Funcs" << std::endl;
    std::cout << "----------------------------------------" 
              << "------------------------------------------------" << std::endl;
    
    size_t totalFiles = 0;
    size_t totalLines = 0;
    size_t totalCode = 0;
    size_t totalComments = 0;
    size_t totalBlank = 0;
    size_t totalFunctions = 0;
    
    for (const auto& [ext, stats] : sortedStats) {
        double pct = grandTotalLines > 0 ? 
            (100.0 * static_cast<double>(stats.totalLines) / grandTotalLines) : 0.0;
        
        std::ostringstream pctStream;
        pctStream << std::fixed << std::setprecision(1) << pct << "%";
        
        std::cout << std::left << std::setw(10) << ext 
                  << std::right << std::setw(8) << formatNumber(stats.fileCount)
                  << std::setw(10) << formatNumber(stats.totalLines)
                  << std::setw(8) << pctStream.str()
                  << std::setw(10) << formatNumber(stats.totalCodeLines)
                  << std::setw(10) << formatNumber(stats.totalCommentLines)
                  << std::setw(8) << formatNumber(stats.totalBlankLines)
                  << std::setw(10) << formatNumber(stats.totalFunctions) << std::endl;
        
        totalFiles += stats.fileCount;
        totalLines += stats.totalLines;
        totalCode += stats.totalCodeLines;
        totalComments += stats.totalCommentLines;
        totalBlank += stats.totalBlankLines;
        totalFunctions += stats.totalFunctions;
    }
    
    std::cout << "----------------------------------------" 
              << "------------------------------------------------" << std::endl;
    
    double totalPct = 100.0;
    std::ostringstream totalPctStream;
    totalPctStream << std::fixed << std::setprecision(1) << totalPct << "%";
    
    std::cout << std::left << std::setw(10) << "TOTAL" 
              << std::right << std::setw(8) << formatNumber(totalFiles)
              << std::setw(10) << formatNumber(totalLines)
              << std::setw(8) << totalPctStream.str()
              << std::setw(10) << formatNumber(totalCode)
              << std::setw(10) << formatNumber(totalComments)
              << std::setw(8) << formatNumber(totalBlank)
              << std::setw(10) << formatNumber(totalFunctions) << std::endl;
    std::cout << "========================================" 
              << "================================================" << std::endl;
}

// Print standard report
void printStandardReport() {
    size_t totalFiles = 0;
    size_t totalLines = 0;
    size_t totalCode = 0;
    size_t totalComments = 0;
    size_t totalBlank = 0;
    size_t totalFunctions = 0;
    
    for (const auto& result : fileResults) {
        if (result.success) {
            totalFiles++;
            totalLines += result.lines;
            totalCode += result.codeLines;
            totalComments += result.commentLines;
            totalBlank += result.blankLines;
            totalFunctions += result.functionCount;
        }
    }
    
    std::cout << "\n========================================" << std::endl;
    std::cout << "Lines of Code (LOC) Report" << std::endl;
    std::cout << "========================================" << std::endl;
    std::cout << "Files processed:     " << formatNumber(totalFiles) << std::endl;
    std::cout << "Total lines:         " << formatNumber(totalLines) << std::endl;
    std::cout << "Code lines:          " << formatNumber(totalCode) << std::endl;
    std::cout << "Comment lines:       " << formatNumber(totalComments) << std::endl;
    std::cout << "Blank lines:         " << formatNumber(totalBlank) << std::endl;
    std::cout << "Functions:           " << formatNumber(totalFunctions) << std::endl;
    
    if (totalFiles > 0) {
        double average = static_cast<double>(totalLines) / totalFiles;
        std::cout << "Average lines/file:  " << std::fixed << std::setprecision(1) << average << std::endl;
    }
    std::cout << "========================================" << std::endl;
}

// Print search results
void printSearchResults() {
    size_t totalMatches = 0;
    size_t filesWithMatches = 0;
    
    for (const auto& fileResult : searchResults) {
        if (!fileResult.matches.empty()) {
            filesWithMatches++;
            totalMatches += fileResult.matches.size();
        }
    }
    
    if (totalMatches == 0) {
        std::cout << "\nNo matches found for pattern: " << searchOpts.pattern << std::endl;
        return;
    }
    
    // File-only mode
    if (searchOpts.filesOnly) {
        std::cout << "\n========================================" << std::endl;
        std::cout << "Matching Files" << std::endl;
        std::cout << "========================================" << std::endl;
        std::cout << "Pattern: " << searchOpts.pattern << std::endl;
        std::cout << "Files with matches: " << filesWithMatches << std::endl;
        std::cout << "Total matches: " << totalMatches << std::endl;
        std::cout << "========================================" << std::endl;
        for (const auto& fileResult : searchResults) {
            if (fileResult.matches.empty()) continue;
            std::cout << fs::absolute(fileResult.filepath).string() << std::endl;
        }
        return;
    }
    
    std::cout << "\n========================================" << std::endl;
    std::cout << "Search Results" << std::endl;
    std::cout << "========================================" << std::endl;
    std::cout << "Pattern: " << searchOpts.pattern << std::endl;
    std::cout << "Files with matches: " << filesWithMatches << std::endl;
    std::cout << "Total matches: " << totalMatches << std::endl;
    std::cout << "Context: ";
    if (searchOpts.contextLines > 0) {
        std::cout << "--context " << searchOpts.contextLines << " ";
    } else {
        if (searchOpts.beforeLines > 0) std::cout << "--before " << searchOpts.beforeLines << " ";
        if (searchOpts.afterLines > 0) std::cout << "--after " << searchOpts.afterLines << " ";
    }
    if (searchOpts.blockLevels > 0) std::cout << "--block-levels " << searchOpts.blockLevels << " ";
    if (searchOpts.wholeFunction) std::cout << "--scope function ";
    std::cout << std::endl;
    std::cout << "========================================" << std::endl;
    
    for (const auto& fileResult : searchResults) {
        if (fileResult.matches.empty()) continue;
        
        // Get just the filename for compact display
        std::string fullPath = fs::absolute(fileResult.filepath).string();
        std::string filename = fileResult.filepath.filename().string();
        
        for (const auto& match : fileResult.matches) {
            // Determine what range to show
            size_t displayStart = match.lineNumber;
            size_t displayEnd = match.lineNumber;
            
            if (searchOpts.wholeFunction || searchOpts.blockLevels > 0) {
                if (match.funcStartLine > 0 && match.funcEndLine > 0) {
                    displayStart = match.funcStartLine;
                    displayEnd = match.funcEndLine;
                }
            } else {
                if (searchOpts.beforeLines > 0) {
                    displayStart = std::max(size_t(1), match.lineNumber - static_cast<size_t>(searchOpts.beforeLines));
                }
                if (searchOpts.afterLines > 0) {
                    displayEnd = match.lineNumber + static_cast<size_t>(searchOpts.afterLines);
                }
            }
            
            // Smart comment inclusion: if line before start is a comment, go back to first non-comment
            size_t actualStart = displayStart;
            if (searchOpts.includeComments && actualStart > 1) {
                std::string ext = getExtension(fileResult.filepath);
                CommentStyle style = getCommentStyle(ext);
                
                // Walk backwards through contextBefore to find consecutive comment lines
                for (int i = static_cast<int>(match.contextBefore.size()) - 1; i >= 0; --i) {
                    const std::string& line = match.contextBefore[i];
                    std::string trimmed = trim(line);
                    
                    bool isComment = false;
                    // Check if line is a comment
                    for (const auto& marker : style.singleLine) {
                        if (startsWithIgnoreCase(trimmed, marker)) {
                            isComment = true;
                            break;
                        }
                    }
                    // Check multi-line comment markers
                    if (!isComment) {
                        for (const auto& [start, end] : style.multiLine) {
                            if (startsWith(trimmed, start)) {
                                isComment = true;
                                break;
                            }
                        }
                    }
                    // Check if blank line (stop here)
                    if (trimmed.empty()) {
                        break;
                    }
                    
                    if (isComment) {
                        actualStart--;
                    } else {
                        break;
                    }
                }
            }
            
            size_t lineCount = displayEnd - actualStart + 1;
            
            // Print header - agent mode gets minimal info
            if (searchOpts.agentMode) {
                std::cout << "\n" << fullPath << ":" << actualStart << "-" << displayEnd << std::endl;
            } else {
                std::cout << "\n" << fullPath << ":" << actualStart << "-" << displayEnd 
                          << " (" << lineCount << " lines, match at " << match.lineNumber << ")" << std::endl;
            }
            
            if (!searchOpts.agentMode) {
                std::cout << std::string(60, '-') << std::endl;
            }
            
            // Helper lambda to format a line
            auto formatLine = [&](size_t lineNum, const std::string& content, bool isMatch) -> std::string {
                if (searchOpts.agentMode) {
                    return content;
                }
                std::string result;
                if (searchOpts.showLineNumbers) {
                    result += std::to_string(lineNum) + ":";
                }
                if (isMatch && searchOpts.showMatchMarker) {
                    result += ">>> " + content;
                } else {
                    result += content;
                }
                return result;
            };
            
            // Show lines before match (including smart-included comments)
            for (size_t i = actualStart; i < match.lineNumber; ++i) {
                size_t idx = i - actualStart;
                size_t contextIdx = match.contextBefore.size() - (match.lineNumber - actualStart) + idx;
                if (contextIdx < match.contextBefore.size()) {
                    std::cout << formatLine(i, match.contextBefore[contextIdx], false) << std::endl;
                }
            }
            
            // Show match line
            std::cout << formatLine(match.lineNumber, match.lineContent, true) << std::endl;
            
            // Show context lines after match line
            for (size_t i = match.lineNumber + 1; i <= displayEnd; ++i) {
                size_t idx = i - match.lineNumber - 1;
                if (idx < match.contextAfter.size()) {
                    std::cout << formatLine(i, match.contextAfter[idx], false) << std::endl;
                }
            }
        }
    }
}

void printUsage(const char* programName) {
    std::cout << "loc - Locate code in the current project" << std::endl;
    std::cout << "\nUsage:" << std::endl;
    std::cout << "  " << programName << " <term> [path] [options]" << std::endl;
    std::cout << "  " << programName << " <term> --path <path> [options]" << std::endl;
    std::cout << std::endl;
    std::cout << "  " << programName << " --count [path] [count-options]" << std::endl;
    std::cout << "  " << programName << " --summary [path] [count-options]" << std::endl;
    std::cout << "  " << programName << " --tree [path] [count-options]" << std::endl;
    std::cout << std::endl;
    std::cout << "  " << programName << " --agent:<cmd> [options...]" << std::endl;
    std::cout << "  " << programName << " -? | --help" << std::endl;
    std::cout << "  " << programName << " -v | --version" << std::endl;
    std::cout << "\nHuman locate options:" << std::endl;
    std::cout << "  --path <path>           Explicit search root (default: current directory)" << std::endl;
    std::cout << "  --files                 Print each matching file once (no matching lines)" << std::endl;
    std::cout << "  --context [N]           Show N lines before and after each match (default: 2)" << std::endl;
    std::cout << "  --before N, -bN         Show N lines before each match" << std::endl;
    std::cout << "  --after N, -aN          Show N lines after each match" << std::endl;
    std::cout << "  --scope function|class|block  Show whole containing scope" << std::endl;
    std::cout << "  --block-levels N        Brace/paren levels for block scope" << std::endl;
    std::cout << "  --kind auto|function|variable|class|text  Kind filtering" << std::endl;
    std::cout << "  --role all|definition|assignment|read     Role filtering" << std::endl;
    std::cout << "  --glob                  Use glob patterns (* and ?) instead of regex" << std::endl;
    std::cout << "  --case-sensitive        Enable case-sensitive search (default: insensitive)" << std::endl;
    std::cout << "  --no-lines              Hide line numbers" << std::endl;
    std::cout << "  --no-marker             Hide match marker" << std::endl;
    std::cout << "  --no-comments           Disable smart comment inclusion" << std::endl;
    std::cout << "\nCount options:" << std::endl;
    std::cout << "  --count [path]          Count lines of code" << std::endl;
    std::cout << "  --summary [path]        Show summary by file type" << std::endl;
    std::cout << "  --tree [path]           Show directory tree report" << std::endl;
    std::cout << "  --depth N, -dN          Max directory depth" << std::endl;
    std::cout << "\nAgent Mode:" << std::endl;
    std::cout << "  --agent:<cmd>           Machine-readable agent commands" << std::endl;
    std::cout << "  --agent:help            Show full agent command help" << std::endl;
    std::cout << "\nLocate Examples:" << std::endl;
    std::cout << "  " << programName << " ApplyPatch              # Locate ApplyPatch in current directory" << std::endl;
    std::cout << "  " << programName << " ApplyPatch src          # Locate in src/" << std::endl;
    std::cout << "  " << programName << " \"TODO|FIXME\" src        # Regex search" << std::endl;
    std::cout << "  " << programName << " \"Get*Data\" --glob       # Glob pattern search" << std::endl;
    std::cout << "  " << programName << " foo --context 3         # Show 3 lines of context" << std::endl;
    std::cout << "  " << programName << " foo --files             # List matching files only" << std::endl;
    std::cout << "\nCount Examples:" << std::endl;
    std::cout << "  " << programName << " --count                 # Count in current directory" << std::endl;
    std::cout << "  " << programName << " --count src             # Count in src/" << std::endl;
    std::cout << "  " << programName << " --summary src           # Summary by file type" << std::endl;
    std::cout << "  " << programName << " --tree .                # Tree report" << std::endl;
    std::cout << "  " << programName << " --count . --summary --tree  # Combined reports" << std::endl;
    std::cout << "\nNotes:" << std::endl;
    std::cout << "  - Pattern matching uses ECMAScript regex syntax by default" << std::endl;
    std::cout << "  - Search is case-insensitive unless --case-sensitive is used" << std::endl;
    std::cout << "  - Special chars in patterns need escaping with \\ " << std::endl;
    std::cout << "  - Supports 60+ programming languages" << std::endl;
}

int main(int argc, char* argv[]) {
    // Agent mode detection: if any arg starts with --agent:, dispatch to agent handler.
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg.rfind("--agent:", 0) == 0) {
            return loc::RunAgentMode(argc, argv);
        }
    }

    enum class Mode { Locate, Count, Help, Version };
    Mode mode = Mode::Locate;
    fs::path searchDir = fs::current_path();
    std::string explicitPath;
    bool hasExplicitPath = false;
    std::vector<std::string> positionals;

    // Parse command line arguments
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        std::string argLower = toLower(arg);
        
        // Help
        if (argLower == "--help" || argLower == "-help" || argLower == "-?" || 
            argLower == "-h" || argLower == "/?" || argLower == "/help" || argLower == "/h") {
            printUsage(argv[0]);
            return 0;
        }
        
        // Version
        if (argLower == "--version" || argLower == "-version" || argLower == "-v") {
            std::cout << "loc version 1.0" << std::endl;
            return 0;
        }
        
        // Count/report mode flags
        if (argLower == "--count") {
            mode = Mode::Count;
            continue;
        }
        if (argLower == "--summary") {
            mode = Mode::Count;
            showSummary = true;
            continue;
        }
        if (argLower == "--tree") {
            mode = Mode::Count;
            showTree = true;
            continue;
        }
        
        // Explicit path
        if (argLower == "--path") {
            if (i + 1 >= argc) {
                std::cerr << "Error: --path requires a path argument." << std::endl;
                return 1;
            }
            explicitPath = argv[++i];
            hasExplicitPath = true;
            continue;
        }
        
        // Context
        if (argLower == "--context") {
            if (i + 1 < argc) {
                std::string next = argv[i + 1];
                if (!next.empty() && next[0] != '-') {
                    try {
                        int val = std::stoi(next);
                        searchOpts.contextLines = val;
                        searchOpts.beforeLines = val;
                        searchOpts.afterLines = val;
                        ++i;
                        continue;
                    } catch (...) {
                        // Not a number, leave as default
                    }
                }
            }
            searchOpts.contextLines = 2;
            searchOpts.beforeLines = 2;
            searchOpts.afterLines = 2;
            continue;
        }
        
        // Before
        if (argLower == "--before") {
            if (i + 1 >= argc) {
                std::cerr << "Error: --before requires a number." << std::endl;
                return 1;
            }
            try {
                searchOpts.beforeLines = std::stoi(argv[++i]);
            } catch (...) {
                std::cerr << "Error: --before requires a valid number." << std::endl;
                return 1;
            }
            continue;
        }
        if (argLower.length() >= 2 && argLower[0] == '-' && argLower[1] == 'b') {
            try {
                searchOpts.beforeLines = std::stoi(arg.substr(2));
            } catch (...) {
                std::cerr << "Error: -b requires a valid number." << std::endl;
                return 1;
            }
            continue;
        }
        
        // After
        if (argLower == "--after") {
            if (i + 1 >= argc) {
                std::cerr << "Error: --after requires a number." << std::endl;
                return 1;
            }
            try {
                searchOpts.afterLines = std::stoi(argv[++i]);
            } catch (...) {
                std::cerr << "Error: --after requires a valid number." << std::endl;
                return 1;
            }
            continue;
        }
        if (argLower.length() >= 2 && argLower[0] == '-' && argLower[1] == 'a') {
            try {
                searchOpts.afterLines = std::stoi(arg.substr(2));
            } catch (...) {
                std::cerr << "Error: -a requires a valid number." << std::endl;
                return 1;
            }
            continue;
        }
        
        // Scope
        if (argLower == "--scope") {
            if (i + 1 >= argc) {
                std::cerr << "Error: --scope requires function|class|block." << std::endl;
                return 1;
            }
            std::string scopeVal = toLower(argv[++i]);
            if (scopeVal == "function") {
                searchOpts.wholeFunction = true;
            } else if (scopeVal == "block") {
                if (searchOpts.blockLevels == 0) searchOpts.blockLevels = 1;
            } else if (scopeVal == "class") {
                // Accepted but not yet wired to specific class extraction
            } else {
                std::cerr << "Error: --scope requires function|class|block." << std::endl;
                return 1;
            }
            continue;
        }
        
        // Block levels
        if (argLower == "--block-levels") {
            if (i + 1 >= argc) {
                std::cerr << "Error: --block-levels requires a number." << std::endl;
                return 1;
            }
            try {
                searchOpts.blockLevels = std::stoi(argv[++i]);
            } catch (...) {
                std::cerr << "Error: --block-levels requires a valid number." << std::endl;
                return 1;
            }
            continue;
        }
        
        // Kind
        if (argLower == "--kind") {
            if (i + 1 >= argc) {
                std::cerr << "Error: --kind requires auto|function|variable|class|text." << std::endl;
                return 1;
            }
            std::string kindVal = toLower(argv[++i]);
            if (!isValidHumanKind(kindVal)) {
                std::cerr << "Error: --kind requires auto|function|variable|class|text." << std::endl;
                return 1;
            }
            searchOpts.kind = kindVal;
            continue;
        }
        
        // Role
        if (argLower == "--role") {
            if (i + 1 >= argc) {
                std::cerr << "Error: --role requires all|definition|assignment|read." << std::endl;
                return 1;
            }
            std::string roleVal = toLower(argv[++i]);
            if (!isValidRoleValue(roleVal)) {
                std::cerr << "Error: --role requires all|definition|assignment|read." << std::endl;
                return 1;
            }
            searchOpts.role = roleVal;
            continue;
        }
        
        // Depth
        if (argLower == "--depth") {
            if (i + 1 >= argc) {
                std::cerr << "Error: --depth requires a number." << std::endl;
                return 1;
            }
            try {
                maxDepth = std::stoi(argv[++i]);
            } catch (...) {
                std::cerr << "Error: --depth requires a valid number." << std::endl;
                return 1;
            }
            continue;
        }
        if (argLower.length() >= 2 && argLower[0] == '-' && argLower[1] == 'd') {
            try {
                maxDepth = std::stoi(arg.substr(2));
            } catch (...) {
                std::cerr << "Error: -d requires a valid number." << std::endl;
                return 1;
            }
            continue;
        }
        
        // Boolean flags
        if (argLower == "--files") {
            searchOpts.filesOnly = true;
            continue;
        }
        if (argLower == "--glob") {
            searchOpts.globMode = true;
            continue;
        }
        if (argLower == "--case-sensitive" || argLower == "-i") {
            searchOpts.caseSensitive = true;
            continue;
        }
        if (argLower == "--no-lines") {
            searchOpts.showLineNumbers = false;
            continue;
        }
        if (argLower == "--no-marker") {
            searchOpts.showMatchMarker = false;
            continue;
        }
        if (argLower == "--no-comments") {
            searchOpts.includeComments = false;
            continue;
        }
        if (argLower == "--agent") {
            searchOpts.agentMode = true;
            searchOpts.showLineNumbers = false;
            searchOpts.showMatchMarker = false;
            continue;
        }
        
        // Reject old ambiguous forms
        if (argLower.length() >= 5 && argLower.substr(0, 5) == "block" && argLower != "block") {
            std::cerr << "Error: '" << arg << "' is not a valid argument. Use --scope block --block-levels N." << std::endl;
            return 1;
        }
        if (argLower == "function") {
            std::cerr << "Error: 'function' is not a valid bare argument. Use --scope function." << std::endl;
            return 1;
        }
        if (argLower == "/tree" || argLower == "-tree") {
            std::cerr << "Error: '" << arg << "' is not valid. Use --tree." << std::endl;
            return 1;
        }
        if (argLower == "/summary" || argLower == "-summary") {
            std::cerr << "Error: '" << arg << "' is not valid. Use --summary." << std::endl;
            return 1;
        }
        
        // Positional arguments
        if (!arg.empty() && arg[0] != '-') {
            positionals.push_back(arg);
        } else {
            std::cerr << "Error: Unknown option '" << arg << "'." << std::endl;
            return 1;
        }
    }
    
    // Determine mode and validate arguments
    if (mode == Mode::Locate) {
        if (positionals.empty()) {
            if (argc > 1) {
                // Flags provided but no term
                std::cerr << "Error: No search term specified." << std::endl;
                return 1;
            }
            // No arguments: default to count mode (preserves old bare `loc` behavior)
            mode = Mode::Count;
        } else {
            searchOpts.pattern = positionals[0];
            searchOpts.searchActive = true;
            
            if (positionals.size() >= 2) {
                if (hasExplicitPath) {
                    std::cerr << "Error: Cannot specify both a positional path and --path." << std::endl;
                    return 1;
                }
                searchDir = positionals[1];
            } else if (hasExplicitPath) {
                searchDir = explicitPath;
            }
            
            if (positionals.size() > 2) {
                std::cerr << "Error: Too many positional arguments for locate mode." << std::endl;
                return 1;
            }
        }
    }
    
    if (mode == Mode::Count) {
        if (!positionals.empty()) {
            searchDir = positionals[0];
            if (positionals.size() > 1) {
                std::cerr << "Error: Too many positional arguments for count mode." << std::endl;
                return 1;
            }
        }
    }
    
    // Validate path
    if (!fs::exists(searchDir) || !fs::is_directory(searchDir)) {
        std::cerr << "Error: '" << searchDir << "' is not a valid directory." << std::endl;
        return 1;
    }
    
    if (searchOpts.searchActive) {
        if (searchOpts.pattern.empty()) {
            std::cerr << "Error: Search mode activated but no pattern specified." << std::endl;
            return 1;
        }
        std::cout << "Searching for pattern: " << searchOpts.pattern << std::endl;
        std::cout << "In directory: " << fs::absolute(searchDir) << std::endl;
    } else {
        std::cout << "Counting lines of code in: " << fs::absolute(searchDir) << std::endl;
    }
    std::cout << "Using up to 8 threads..." << std::endl;
    std::cout << "Scanning for files..." << std::endl;
    
    // Start worker threads
    const size_t numThreads = 8;
    std::vector<std::thread> threads;
    for (size_t i = 0; i < numThreads; ++i) {
        if (searchOpts.searchActive) {
            threads.emplace_back(searchWorkerThread);
        } else {
            threads.emplace_back(workerThread);
        }
    }
    
    // Dispatch files to workers
    size_t filesDispatched = 0;
    try {
        auto getDepth = [&](const fs::path& p) -> int {
            auto rel = fs::relative(p, searchDir);
            int depth = 0;
            for (const auto& part : rel) {
                if (part != "." && part != "..") {
                    depth++;
                }
            }
            return depth - 1;
        };
        
        fs::recursive_directory_iterator it(
            searchDir, fs::directory_options::skip_permission_denied);
        const fs::recursive_directory_iterator end;
        for (; it != end; ++it) {
            const auto& entry = *it;
            std::error_code ec;
            bool isDirectory = entry.is_directory(ec);
            if (!ec && isDirectory && isIgnoredScanDirectory(entry.path().filename().string())) {
                it.disable_recursion_pending();
                continue;
            }

            if (maxDepth >= 0) {
                int currentDepth = getDepth(entry.path());
                if (currentDepth > maxDepth) {
                    if (!ec && isDirectory) {
                        it.disable_recursion_pending();
                    }
                    continue;
                }
            }

            ec.clear();
            if (entry.is_regular_file(ec) && !ec && isCodeFile(entry.path())) {
                WorkItem item{entry.path()};
                
                {
                    std::lock_guard<std::mutex> lock(queueMutex);
                    workQueue.push(item);
                }
                cv.notify_one();
                filesDispatched++;
            }
        }
    } catch (const fs::filesystem_error& e) {
        std::cerr << "Warning: Filesystem error during scan: " << e.what() << std::endl;
    }
    
    std::cout << "Found " << filesDispatched << " code files. Processing..." << std::endl;
    
    // Signal workers that no more files are coming
    {
        std::lock_guard<std::mutex> lock(queueMutex);
        done = true;
    }
    cv.notify_all();
    
    // Wait for all workers to finish
    for (auto& t : threads) {
        t.join();
    }
    
    // Output results
    if (searchOpts.searchActive) {
        printSearchResults();
    } else {
        if (showTree) {
            DirectoryNode root;
            root.path = searchDir;
            buildDirectoryTree(root, searchDir);
            calculateTotals(root);
            
            std::cout << "\n========================================" << std::endl;
            std::cout << "Directory Tree (Extension: Files, Lines)" << std::endl;
            std::cout << "========================================" << std::endl;
            printTree(root);
        }
        
        if (showSummary) {
            printSummary(searchDir);
        }
        
        if (!showTree && !showSummary) {
            printStandardReport();
        }
    }
    
    return 0;
}
