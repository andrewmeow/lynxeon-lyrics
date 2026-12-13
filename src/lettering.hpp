#pragma once

// Original 5x7 lettering for the two sets of button captions.
// Each row uses the low five bits, most significant pixel on the left.
namespace lettering {
struct Glyph {
    wchar_t key;
    unsigned char rows[7];
};
constexpr Glyph alphabet[] = {{L'A', {14, 17, 17, 31, 17, 17, 17}},
                              {L'C', {15, 16, 16, 16, 16, 16, 15}},
                              {L'D', {30, 17, 17, 17, 17, 17, 30}},
                              {L'E', {31, 16, 16, 30, 16, 16, 31}},
                              {L'F', {31, 16, 16, 30, 16, 16, 16}},
                              {L'H', {17, 17, 17, 31, 17, 17, 17}},
                              {L'I', {14, 4, 4, 4, 4, 4, 14}},
                              {L'L', {16, 16, 16, 16, 16, 16, 31}},
                              {L'N', {17, 17, 25, 21, 19, 17, 17}},
                              {L'O', {14, 17, 17, 17, 17, 17, 14}},
                              {L'R', {30, 17, 17, 30, 20, 18, 17}},
                              {L'S', {15, 16, 16, 14, 1, 1, 30}},
                              {L'T', {31, 4, 4, 4, 4, 4, 4}},
                              {L'U', {17, 17, 17, 17, 17, 17, 14}},
                              {L'В', {30, 17, 17, 30, 17, 17, 30}},
                              {L'И', {17, 17, 19, 21, 25, 17, 17}},
                              {L'Й', {10, 4, 17, 19, 21, 25, 17}},
                              {L'К', {17, 18, 20, 24, 20, 18, 17}},
                              {L'Л', {7, 9, 9, 9, 9, 9, 17}},
                              {L'П', {31, 17, 17, 17, 17, 17, 17}},
                              {L'Р', {30, 17, 17, 30, 16, 16, 16}},
                              {L'Ф', {4, 14, 21, 21, 21, 14, 4}},
                              {L'Ш', {21, 21, 21, 21, 21, 21, 31}},
                              {L'Ы', {17, 17, 17, 29, 21, 21, 29}},
                              {L'Ь', {16, 16, 16, 30, 17, 17, 30}},
                              {L'Э', {30, 1, 1, 15, 1, 1, 30}},
                              {L'0', {14, 17, 19, 21, 25, 17, 14}},
                              {L'1', {4, 12, 4, 4, 4, 4, 14}},
                              {L'2', {14, 17, 1, 2, 4, 8, 31}},
                              {L'3', {30, 1, 1, 14, 1, 1, 30}},
                              {L'4', {2, 6, 10, 18, 31, 2, 2}},
                              {L'5', {31, 16, 16, 30, 1, 1, 30}},
                              {L'6', {14, 16, 16, 30, 17, 17, 14}},
                              {L'7', {31, 1, 2, 4, 8, 8, 8}},
                              {L'8', {14, 17, 17, 14, 17, 17, 14}},
                              {L'9', {14, 17, 17, 15, 1, 1, 14}},
                              {L'+', {0, 4, 4, 31, 4, 4, 0}},
                              {L'-', {0, 0, 0, 31, 0, 0, 0}},
                              {L'.', {0, 0, 0, 0, 0, 0, 16}},
                              {L',', {0, 0, 0, 0, 0, 8, 16}},
                              {L' ', {}}};
inline const Glyph* lookup(wchar_t c) {
    switch (c) {
    case L'А':
        c = L'A';
        break;
    case L'О':
        c = L'O';
        break;
    case L'С':
    case L'с':
        c = L'C';
        break;
    case L'Н':
        c = L'H';
        break;
    case L'Е':
        c = L'E';
        break;
    case L'Т':
        c = L'T';
        break;
    case L'−':
        c = L'-';
        break;
    }
    for (auto& glyph : alphabet)
        if (glyph.key == c)
            return &glyph;
    return nullptr;
}
inline int advance(wchar_t c) {
    return c == L' ' ? 4 : c == L'.' || c == L',' ? 3 : 6;
}
inline bool draw(HDC dc, RECT box, const W& label) {
    int width = -1;
    for (auto c : label) {
        if (!lookup(c))
            return false;
        width += advance(c);
    }
    if (width > box.right - box.left - 4)
        return false;
    int x = (box.left + box.right - width) / 2, y = (box.top + box.bottom - 7) / 2;
    const auto color = GetTextColor(dc);
    for (auto c : label) {
        auto glyph = lookup(c);
        for (int row = 0; row < 7; row++)
            for (int col = 0; col < 5; col++)
                if (glyph->rows[row] & (16 >> col))
                    SetPixelV(dc, x + col, y + row, color);
        x += advance(c);
    }
    return true;
}
} // namespace lettering
