#include "launcher/UrlRedaction.hpp"

#include <iostream>
#include <string>
#include <string_view>

using reg::launcher::detail::redactUrlForDisplay;

int main() {
    struct Case { std::string_view input; std::string_view output; };
    const Case cases[] = {
        {"", ""},
        {"https://example.invalid/path", "https://example.invalid/path"},
        {"https://dummyuser:dummypass@example.invalid/path", "https://***@example.invalid/path"},
        {"https://name:p%40ss@example.invalid/a", "https://***@example.invalid/a"},
        {"https://u:p@other@example.invalid/a", "https://***@example.invalid/a"},
        {"https://example.invalid/path?dummykey=dummysecret", "https://example.invalid/path?***"},
        {"https://example.invalid/path?one=onevalue&two=twovalue", "https://example.invalid/path?***"},
        {"https://example.invalid/path#dummysecret", "https://example.invalid/path#***"},
        {"https://u:p@example.invalid/a?q=secret#fragment", "https://***@example.invalid/a?***#***"},
        {"https://example.invalid/a?x=@dummy", "https://example.invalid/a?***"},
        {"https://example.invalid/a#fragment?secret", "https://example.invalid/a#***"},
        {"https://example.invalid/a#?", "https://example.invalid/a#***"},
        {"https://example.invalid/a?", "https://example.invalid/a?***"},
        {"https://example.invalid/a?#", "https://example.invalid/a?***#***"},
        {"https://[::1]:8080/a?q=secret", "https://[::1]:8080/a?***"},
        {"https://example.invalid/a@label", "https://example.invalid/a@label"},
        {"HTTPS+test://example.invalid/a", "HTTPS+test://example.invalid/a"},
        {"dummysecret", "***"},
        {"dummy secret://example.invalid/a", "***"},
        {"1https://example.invalid", "***"},
        {"https:///path", "***"},
        {"https://", "***"},
        {"https://dummysecret@", "***"},
        {"https://example.invalid/a\ndummysecret", "***"},
        {"https://example.invalid/a\t", "***"},
        {std::string_view("https://x/a\0secret", 18), "***"},
    };
    int count = 0;
    for (const auto& test : cases) {
        ++count;
        if (redactUrlForDisplay(test.input) != test.output) {
            std::cerr << "FAIL case " << count << '\n';
            return 1;
        }
    }
    // Exercise arbitrary (including percent-encoded) parameter contents.
    for (int i = 0; i < 1000; ++i) {
        auto url = "https://example.invalid/p?q=sentinel-" + std::to_string(i)
            + "%40%3F%23&unused=also-secret#fragment";
        if (redactUrlForDisplay(url) != "https://example.invalid/p?***#***") return 2;
    }
    std::cout << "PASS " << count << " exact cases and 1000 generated query/fragment cases\n";
}
