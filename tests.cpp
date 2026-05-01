// Unit tests for loc.exe functionality
// Compile with: cl /std:c++17 /EHsc tests.cpp

#include <iostream>
#include <fstream>
#include <filesystem>
#include <cstdlib>

namespace fs = std::filesystem;

// Helper to create test file
void createTestFile(const fs::path& path, const std::string& content) {
    fs::create_directories(path.parent_path());
    std::ofstream f(path);
    f << content;
}

// Test depth functionality
bool testDepth() {
    std::cout << "Testing depth functionality..." << std::endl;
    
    // Create test structure
    fs::path testDir = "test_depth_dir";
    if (fs::exists(testDir)) {
        fs::remove_all(testDir);
    }
    
    createTestFile(testDir / "root.cpp", "// root\n");
    createTestFile(testDir / "level1" / "l1.cpp", "// level1\n");
    createTestFile(testDir / "level1" / "level2" / "l2.cpp", "// level2\n");
    createTestFile(testDir / "level1" / "level2" / "level3" / "l3.cpp", "// level3\n");
    
    // Test commands
    struct TestCase {
        const char* args;
        int expectedFiles;
        const char* description;
    };
    
    TestCase tests[] = {
        { "test_depth_dir /summary", 4, "Unlimited depth" },
        { "test_depth_dir -d0 /summary", 1, "Depth 0 (root only)" },
        { "test_depth_dir -d1 /summary", 2, "Depth 1" },
        { "test_depth_dir --depth2 /summary", 3, "Depth 2" },
        { "test_depth_dir --depth3 /summary", 4, "Depth 3" },
    };
    
    bool allPassed = true;
    for (const auto& test : tests) {
        std::string cmd = std::string(".\\loc.exe ") + test.args + " > test_output.txt 2>&1";
        int result = std::system(cmd.c_str());
        
        // Parse output for file count
        std::ifstream output("test_output.txt");
        std::string line;
        int foundFiles = -1;
        while (std::getline(output, line)) {
            if (line.find("TOTAL") != std::string::npos) {
                // Parse the number from TOTAL line
                sscanf(line.c_str(), "TOTAL %d", &foundFiles);
                break;
            }
        }
        
        bool passed = (foundFiles == test.expectedFiles);
        std::cout << "  " << (passed ? "PASS" : "FAIL") << ": " 
                  << test.description << " - expected " << test.expectedFiles 
                  << ", got " << foundFiles << std::endl;
        
        if (!passed) allPassed = false;
    }
    
    // Cleanup
    fs::remove_all(testDir);
    fs::remove("test_output.txt");
    
    return allPassed;
}

// Test search functionality
bool testSearch() {
    std::cout << "Testing search functionality..." << std::endl;
    
    // Create test file
    fs::path testDir = "test_search_dir";
    if (fs::exists(testDir)) {
        fs::remove_all(testDir);
    }
    
    createTestFile(testDir / "test.cpp", 
        "// Test file\n"
        "void foo() {\n"
        "    // Comment inside\n"
        "    int x = 42;\n"
        "}\n"
        "\n"
        "void bar() {\n"
        "    foo();\n"
        "}\n");
    
    // Test search with context
    std::string cmd = ".\\loc.exe \"void foo\" test_search_dir -b1 -a2 > test_output.txt 2>&1";
    std::system(cmd.c_str());
    
    // Check output contains expected content
    std::ifstream output("test_output.txt");
    std::string content((std::istreambuf_iterator<char>(output)),
                         std::istreambuf_iterator<char>());
    
    bool hasMatch = content.find("void foo()") != std::string::npos;
    bool hasComment = content.find("// Test file") != std::string::npos;
    
    std::cout << "  " << (hasMatch ? "PASS" : "FAIL") << ": Pattern found" << std::endl;
    std::cout << "  " << (hasComment ? "PASS" : "FAIL") << ": Smart comment inclusion" << std::endl;
    
    // Cleanup
    fs::remove_all(testDir);
    fs::remove("test_output.txt");
    
    return hasMatch && hasComment;
}

// Test agent mode
bool testAgentMode() {
    std::cout << "Testing agent mode..." << std::endl;
    
    fs::path testDir = "test_agent_dir";
    if (fs::exists(testDir)) {
        fs::remove_all(testDir);
    }
    
    createTestFile(testDir / "test.cpp", 
        "// Agent test\n"
        "void test() {}\n");
    
    std::string cmd = ".\\loc.exe \"void test\" test_agent_dir --agent > test_output.txt 2>&1";
    std::system(cmd.c_str());
    
    std::ifstream output("test_output.txt");
    std::string content((std::istreambuf_iterator<char>(output)),
                         std::istreambuf_iterator<char>());
    
    // Agent mode should NOT have line numbers or >>> markers
    bool noLineNumbers = content.find(":void") == std::string::npos;
    bool noMarkers = content.find(">>>") == std::string::npos;
    bool hasContent = content.find("void test()") != std::string::npos;
    
    std::cout << "  " << (noLineNumbers ? "PASS" : "FAIL") << ": No line numbers" << std::endl;
    std::cout << "  " << (noMarkers ? "PASS" : "FAIL") << ": No match markers" << std::endl;
    std::cout << "  " << (hasContent ? "PASS" : "FAIL") << ": Content present" << std::endl;
    
    // Cleanup
    fs::remove_all(testDir);
    fs::remove("test_output.txt");
    
    return noLineNumbers && noMarkers && hasContent;
}

int main() {
    std::cout << "========================================" << std::endl;
    std::cout << "loc.exe Unit Tests" << std::endl;
    std::cout << "========================================" << std::endl;
    std::cout << std::endl;
    
    if (!fs::exists("loc.exe")) {
        std::cerr << "Error: loc.exe not found in current directory" << std::endl;
        return 1;
    }
    
    bool passed = true;
    
    passed &= testDepth();
    std::cout << std::endl;
    
    passed &= testSearch();
    std::cout << std::endl;
    
    passed &= testAgentMode();
    std::cout << std::endl;
    
    std::cout << "========================================" << std::endl;
    if (passed) {
        std::cout << "All tests PASSED!" << std::endl;
        return 0;
    } else {
        std::cout << "Some tests FAILED!" << std::endl;
        return 1;
    }
}
