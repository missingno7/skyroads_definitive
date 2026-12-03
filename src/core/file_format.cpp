#include "file_format.hpp"

#include <exception>

#include "file_io.hpp"

namespace skyroads {

StoredJson read_stored_json(const std::filesystem::path& file, const std::string& format_name, int version) {
    StoredJson stored;
    const std::string name = file.filename().string();
    std::optional<std::vector<std::uint8_t>> bytes;
    try {
        bytes = read_file_if_exists(file);
    } catch (const std::exception& error) {
        stored.keep_file = true;
        stored.problem = std::string(error.what()) + "; it is left as it is";
        return stored;
    }
    if (!bytes) return stored;

    std::string damage;
    try {
        Json value = Json::parse(std::string(bytes->begin(), bytes->end()));
        if (value.is_object()) {
            stored.value = std::move(value);
            if (format_version(stored.value["format"].as_string(""), format_name) > version) {
                stored.keep_file = true;
                stored.problem = newer_version_message(name) + "; it is left as it is";
            }
            return stored;
        }
        damage = "not a JSON object";
    } catch (const std::exception& error) {
        damage = error.what();
    }
    const std::filesystem::path aside = set_aside_corrupt(file);
    stored.keep_file = aside.empty();
    stored.problem = name + " is damaged (" + damage + "); " +
                     (aside.empty() ? std::string("it is left as it is")
                                    : "it was kept as " + aside.filename().string());
    return stored;
}

} // namespace skyroads
