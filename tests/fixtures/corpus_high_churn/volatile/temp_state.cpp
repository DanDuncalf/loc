#include <string>
#include <map>

class StateManager {
public:
    void Load(const std::string& key, int value) {
        states_[key] = value;
    }

    int Get(const std::string& key) const {
        auto it = states_.find(key);
        if (it != states_.end()) return it->second;
        return 0;
    }

    void Reset() {
        states_.clear();
    }

    bool HasChanged(const std::string& key, int current) const {
        return Get(key) != current;
    }

private:
    std::map<std::string, int> states_;
};
