#include "test_main.hpp"

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    int failed_cases = 0;
    for (auto& c : petroltest::registry()) {
        int before = petroltest::failures();
        std::printf("[ RUN  ] %s\n", c.name.c_str());
        c.fn();
        bool ok = petroltest::failures() == before;
        std::printf("[ %s ] %s\n", ok ? "PASS" : "FAIL", c.name.c_str());
        if (!ok) ++failed_cases;
    }
    std::printf("%d case(s) failed\n", failed_cases);
    return failed_cases == 0 ? 0 : 1;
}
