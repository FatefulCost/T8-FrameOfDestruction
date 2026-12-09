#include "stdafx.h"
#include <iostream>
#include <fstream>
#include <map>
#include <vector>
#include <algorithm>
#include <sstream>
#include <filesystem>

namespace ini {
    // Trim leading and trailing whitespace.
    std::string Config::trim(const std::string& str) {
        size_t start = str.find_first_not_of(" \t\n\r\f\v");
        if (start == std::string::npos) return "";

        size_t end = str.find_last_not_of(" \t\n\r\f\v");
        return str.substr(start, end - start + 1);
    }

    Config::Config(const std::string& file) : filepath(file) {}

    // Read all values from the INI file.
    void Config::Read() {
        data.clear();
        std::ifstream file(filepath);

        if (!file.is_open()) {
            throw std::runtime_error("can't open file: " + filepath);
        }

        std::string line;
        std::string currentSection;
        int lineNumber = 0;

        while (std::getline(file, line)) {
            lineNumber++;

            // Trim whitespace from both ends of the line.
            line = trim(line);

            // Skip blank lines and comments.
            if (line.empty() || line[0] == ';' || line[0] == '#') {
                continue;
            }

            // Check for a [section] header.
            if (line[0] == '[' && line.back() == ']') {
                currentSection = line.substr(1, line.length() - 2);
                currentSection = trim(currentSection);
                continue;
            }

            // Parse a key=value pair.
            size_t equalPos = line.find('=');
            if (equalPos != std::string::npos) {
                std::string key = line.substr(0, equalPos);
                std::string value = line.substr(equalPos + 1);

                key = trim(key);
                value = trim(value);

                // Include the section name in the full key.
                std::string fullKey = currentSection.empty() ? key : currentSection + "." + key;
                data[fullKey] = value;
            }
        }

        file.close();
    }

    // Add a key and its value.
    void Config::SetKey(const std::string& key, const std::string& value, const std::string& section = "") {
        std::string fullKey = section.empty() ? key : section + "." + key;
        data[fullKey] = value;
        console::AddLog("added key: " + fullKey + " = " + value);
    }

    // Save all values in alphabetical order by key.
    bool Config::Save() {
        std::ofstream file(filepath);

        if (!file.is_open()) {
            console::AddLogError("can't open file for writing: " + filepath);
            return false;
        }

        // The map already keeps entries sorted by key.
        std::map<std::string, std::map<std::string, std::string>> sections;

        // Group keys by section.
        for (const auto& [fullKey, value] : data) {
            size_t dotPos = fullKey.find('.');
            if (dotPos != std::string::npos) {
                std::string section = fullKey.substr(0, dotPos);
                std::string key = fullKey.substr(dotPos + 1);
                sections[section][key] = value;
            }
            else {
                sections[""][fullKey] = value; // No section
            }
        }

        // Write the entries to the file.
        for (const auto& [section, keys] : sections) {
            if (!section.empty()) {
                file << "[" << section << "]" << std::endl;
            }

            for (const auto& [key, value] : keys) {
                file << key << "=" << value << std::endl;
            }

            if (!section.empty() && sections.size() > 1) {
                file << std::endl; // Separate sections with a blank line.
            }
        }

        file.close();
        console::AddLog("successfully saved " + std::to_string(data.size()) + " entries to " + filepath);
        return true;
    }

    // Remove a key.
    bool Config::RemoveKey(const std::string& key, const std::string& section = "") {
        std::string fullKey = section.empty() ? key : section + "." + key;
        auto it = data.find(fullKey);
        if (it != data.end()) {
            data.erase(it);
            console::AddLog("removed key: " + fullKey);
            return true;
        }
        console::AddLogError("key not found: " + fullKey);
        return false;
    }

    // Look up a value by key.
    std::string Config::GetValue(const std::string& key, const std::string& section = "") {
        std::string fullKey = section.empty() ? key : section + "." + key;
        auto it = data.find(fullKey);
        if (it != data.end()) {
            return it->second;
        }
        return "";
    }

    // Check whether a key exists.
    bool Config::HasKey(const std::string& key, const std::string& section = "") {
        std::string fullKey = section.empty() ? key : section + "." + key;
        return data.find(fullKey) != data.end();
    }

    // Print all entries for debugging.
    void Config::Print() {
        console::AddLog("=== INI File Contents (sorted by keys) ===");
        for (const auto& [key, value] : data) {
            console::AddLog(key + " = " + value);
        }
        console::AddLog("=============================================");
    }

    // Get all keys.
    std::vector<std::string> Config::GetKeys() {
        std::vector<std::string> keys;
        for (const auto& [key, _] : data) {
            keys.push_back(key);
        }
        return keys;
    }

    // Get the keys in a specific section.
    std::vector<std::string> Config::GetKeysInSection(const std::string& section) {
        std::vector<std::string> keys;
        std::string prefix = section.empty() ? "" : section + ".";

        for (const auto& [fullKey, _] : data) {
            if (section.empty()) {
                // Without a section name, select keys that contain no dot.
                if (fullKey.find('.') == std::string::npos) {
                    keys.push_back(fullKey);
                }
            }
            else {
                // Look for keys with the section prefix.
                if (fullKey.find(prefix) == 0 && fullKey.length() > prefix.length()) {
                    std::string key = fullKey.substr(prefix.length());
                    // Exclude nested sections (keys with additional dots).
                    if (key.find('.') == std::string::npos) {
                        keys.push_back(key);
                    }
                }
            }
        }

        return keys;
    }

    // Clear all entries.
    void Config::Clear() {
        data.clear();
        console::AddLog("cleared all data");
    }

    // Get the number of entries.
    size_t Config::Size() {
        return data.size();
    }

    std::string Config::GetPath() {
        return filepath;
    }
}