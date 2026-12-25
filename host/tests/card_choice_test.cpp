// Which graphics card draws (card_choice.hpp).
#include "qilin/host/card_choice.hpp"

#include <cstdio>

int main() {
    using namespace qilin::host;
    int failures = 0;
    const auto check = [&](bool ok, const char* what) {
        if (!ok) std::fprintf(stderr, "FAILED: %s\n", what), ++failures;
    };
    const auto card = [](const char* name, uint8_t id, int score) {
        Card c;
        c.name = name, c.id[0] = id, c.score = score;
        return c;
    };
    std::vector<Card> cards{card("llvmpipe", 1, 1), card("Small", 2, 3), card("Big", 3, 4), card("Big", 4, 4), card("Big", 3, 4)};
    label_cards(cards);
    check(cards[2].label == "Big" && cards[3].label == "Big (2)" && cards[4].label == "Big", "two alike are told apart, one listed twice is one");
    check(choose_card(cards, "") == 2 && choose_card(cards, "Big (2)") == 3 && choose_card(cards, "Big") == 2, "the best, or the one asked for; an old name still counts");
    check(choose_card(cards, "gone") == 2 && choose_card(cards, "llvmpipe") == 0, "one that isn't here: the best; the software one when asked for");
    cards[2].score = cards[4].score = 0;
    check(choose_card(cards, "Big") == 3, "its driver doesn't start: the best of the others");
    for (Card& c : cards) c.score = 0;
    check(choose_card(cards, "") == -1 && choose_card({}, "Big") == -1, "none can draw");
    if (!failures) std::printf("the graphics card's choice: every check passed\n");
    return failures ? 1 : 0;
}
