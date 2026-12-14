// json_lite.hpp - минимальный JSON для протокола торгов.
// Все значения - строки: сообщения плоские, вложенность не нужна.
#pragma once

#include <map>
#include <string>

namespace auction {

class Json {
public:
    Json() = default;
    explicit Json(const std::string& type) { fields_["t"] = type; }

    void set(const std::string& key, const std::string& value) { fields_[key] = value; }
    void set(const std::string& key, const char* value) { fields_[key] = value; }
    void set_int(const std::string& key, long long value);

    bool has(const std::string& key) const;
    std::string get(const std::string& key, const std::string& fallback = "") const;
    long long get_int(const std::string& key, long long fallback = 0) const;

    std::string type() const { return get("t"); }
    std::string dump() const;

    // Разбор строки. Возвращает false, если формат не наш.
    static bool parse(const std::string& line, Json& out);

private:
    std::map<std::string, std::string> fields_;
};

}  // namespace auction
