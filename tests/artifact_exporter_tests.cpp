#include "artifact_exporter.h"

#include <chrono>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>

namespace
{
    void require(const bool condition, const char *message)
    {
        if (!condition)
            throw std::runtime_error(message);
    }

    void wait_for_export(const artifact_exporter &exporter)
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (!exporter.is_ready())
        {
            require(std::chrono::steady_clock::now() < deadline, "export did not complete");
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }

    int count_lines(const std::string &text, const std::string &prefix)
    {
        std::istringstream input{text};
        std::string line;
        int count = 0;
        while (std::getline(input, line))
        {
            if (line.starts_with(prefix))
                ++count;
        }
        return count;
    }

    void test_exports()
    {
        artifact_exporter exporter;
        require(!exporter.is_running() && !exporter.is_ready(), "new exporter should be idle");
        require(exporter.get_result().empty(), "idle exporter should return no result");

        exporter.start_async({{1, 2, 3, 1}});
        wait_for_export(exporter);
        require(!exporter.is_running(), "completed export should not be running");
        const std::string first = exporter.get_result();
        require(count_lines(first, "v ") == 8, "one block should have eight vertices");
        require(count_lines(first, "f ") == 12, "one block should have twelve faces");
        require(first.find("v 0.5 1.5 2.5\n") != std::string::npos, "incorrect block coordinates");
        require(exporter.is_ready(), "cached export should remain ready");
        require(exporter.get_result() == first, "repeated reads should return the cached result");

        exporter.start_async({});
        wait_for_export(exporter);
        require(exporter.get_result().empty(), "empty export should have an empty result");
        require(exporter.is_ready(), "cached empty export should remain ready");
        require(exporter.get_result().empty(), "repeated empty result should remain empty");

        exporter.start_async({{4, 5, 6, 1}, {5, 5, 6, 1}});
        wait_for_export(exporter);
        const std::string second = exporter.get_result();
        require(count_lines(second, "v ") == 16, "second export should have sixteen vertices");
        require(count_lines(second, "f ") == 24, "second export should have twenty-four faces");
        require(second != first, "new export should replace the previous cached result");
        require(exporter.get_result() == second, "second result should also be cached");
    }
}

int main()
{
    try
    {
        test_exports();
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
