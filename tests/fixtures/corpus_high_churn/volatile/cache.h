#ifndef CACHE_H
#define CACHE_H

#include <string>
#include <vector>

struct CacheEntry {
    std::string key;
    std::vector<unsigned char> data;
    double timestamp;
};

struct CacheStats {
    int hits;
    int misses;
    int evictions;
};

class Cache {
public:
    void Put(const std::string& key, const std::vector<unsigned char>& data);
    bool Get(const std::string& key, std::vector<unsigned char>& out);
    CacheStats Stats() const;
};

#endif // CACHE_H
