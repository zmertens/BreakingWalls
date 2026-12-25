#include "tickerbox.h"

#include <iostream>
#include <stdexcept>
#include <string>

namespace
{
    void require(const bool condition, const char *message)
    {
        if (!condition)
            throw std::runtime_error(message);
    }

    void test_scrolling()
    {
        tickerbox ticker;
        ticker.set_message("abcde");
        require(ticker.visible_text(0).empty(), "zero width should return no text");
        require(ticker.visible_text(5) == "abcde", "short message should be shown whole");
        require(ticker.visible_text(3) == "abc", "incorrect initial scroll position");
        ticker.update(tickerbox::STEP_INTERVAL_MS);
        require(ticker.visible_text(3) == "bcd", "ticker should advance one character");
        ticker.update(3 * tickerbox::STEP_INTERVAL_MS);
        require(ticker.visible_text(3) == "e  ", "ticker should scroll through the gap");
        ticker.update(4 * tickerbox::STEP_INTERVAL_MS);
        require(ticker.visible_text(3) == "abc", "ticker should wrap to the start");
    }

    void test_queue_timing()
    {
        tickerbox ticker;
        ticker.push("a");
        ticker.push("b");
        ticker.push("c");
        ticker.update(tickerbox::MIN_DISPLAY_MS - 1);
        require(ticker.get_message() == "a", "message advanced before minimum display time");
        ticker.update(1);
        require(ticker.get_message() == "b", "next queued message should be shown");
        ticker.update(tickerbox::MIN_DISPLAY_MS);
        require(ticker.get_message() == "c", "queued messages should retain their order");

        ticker.set_message("abcdefgh");
        ticker.push("z");
        ticker.update(tickerbox::MIN_DISPLAY_MS);
        require(ticker.get_message() == "abcdefgh", "message advanced before its scroll cycle completed");
        ticker.update(11 * tickerbox::STEP_INTERVAL_MS - tickerbox::MIN_DISPLAY_MS);
        require(ticker.get_message() == "z", "message should advance after a complete cycle");
    }

    void test_queue_overflow_and_replacement()
    {
        tickerbox ticker;
        ticker.push("a");
        ticker.push("");
        for (int i = 0; i < 9; ++i)
            ticker.push(std::to_string(i));
        for (int i = 1; i < 9; ++i)
        {
            ticker.update(tickerbox::MIN_DISPLAY_MS);
            require(ticker.get_message() == std::to_string(i), "queue should discard its oldest pending message");
        }
        ticker.push("x");
        ticker.set_message("y");
        ticker.update(10000);
        require(ticker.get_message() == "y", "setting a message should clear the queue");
    }
}

int main()
{
    try
    {
        test_scrolling();
        test_queue_timing();
        test_queue_overflow_and_replacement();
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
