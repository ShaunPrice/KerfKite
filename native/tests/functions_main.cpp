#include <iostream>
#include <string>

#include "../desktop/functions.hpp"

int main() {
    using kerfkite::Json;
    std::ios::sync_with_stdio(false);
    std::string line;
    while (std::getline(std::cin, line)) {
        Json answer = Json::object();
        try {
            const Json asked = Json::parse(line);
            const auto found = kerfkite::desktop::functions().find(asked.at("call").get<std::string>());
            if (found == kerfkite::desktop::functions().end()) answer["missing"] = asked.at("call");
            else answer["value"] = found->second(asked.at("with"));
        } catch (const std::exception &e) {
            answer["error"] = e.what();
        }
        std::cout << answer.dump() << '\n';
    }
    return 0;
}
