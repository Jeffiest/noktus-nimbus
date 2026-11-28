#include "model_scripts.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <format>
#include <map>
#include <set>
#include <string>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <iconv.h>
#endif

#include "bytes.hpp"

namespace noktus::convert {

using Json = nlohmann::json;

namespace {

// ---- Shift-JIS ----

void PutUtf8(std::string &out, char32_t code) {
    if (code < 0x80) {
        out += static_cast<char>(code);
    } else if (code < 0x800) {
        out += static_cast<char>(0xC0 | code >> 6);
        out += static_cast<char>(0x80 | (code & 0x3F));
    } else if (code < 0x10000) {
        out += static_cast<char>(0xE0 | code >> 12);
        out += static_cast<char>(0x80 | (code >> 6 & 0x3F));
        out += static_cast<char>(0x80 | (code & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | code >> 18);
        out += static_cast<char>(0x80 | (code >> 12 & 0x3F));
        out += static_cast<char>(0x80 | (code >> 6 & 0x3F));
        out += static_cast<char>(0x80 | (code & 0x3F));
    }
}

// A double-byte character through the system's code page 932, Microsoft's Shift-JIS, which the Encoding Standard's Shift_JIS follows; and
// whether that character encodes back to the same two bytes, as it doesn't for the duplicates the code page decodes from several places.
struct Pair {
    std::string utf8;
    bool        decoded = false;
    bool        round_trips = false;
};

#ifdef _WIN32
Pair CodePage932(unsigned char lead, unsigned char trail) {
    Pair       pair;
    const char bytes[2] = {static_cast<char>(lead), static_cast<char>(trail)};
    wchar_t    wide[2];
    const int  count = MultiByteToWideChar(932, MB_ERR_INVALID_CHARS, bytes, 2, wide, 2);
    if (count != 1) {
        return pair;
    }
    pair.decoded = true;
    PutUtf8(pair.utf8, wide[0]);
    char      back[4];
    BOOL      lossy = FALSE;
    const int written = WideCharToMultiByte(932, WC_NO_BEST_FIT_CHARS, wide, 1, back, 4, nullptr, &lossy);
    pair.round_trips = !lossy && written == 2 && std::memcmp(back, bytes, 2) == 0;
    return pair;
}
#else
Pair CodePage932(unsigned char lead, unsigned char trail) {
    // One converter each way, per thread: iconv's state isn't shared.
    struct Converters {
        iconv_t decode = iconv_open("UTF-8", "CP932");
        iconv_t encode = iconv_open("CP932", "UTF-8");
        ~Converters() {
            if (decode != reinterpret_cast<iconv_t>(-1)) {
                iconv_close(decode);
            }
            if (encode != reinterpret_cast<iconv_t>(-1)) {
                iconv_close(encode);
            }
        }
    };
    thread_local Converters converters;
    if (converters.decode == reinterpret_cast<iconv_t>(-1) || converters.encode == reinterpret_cast<iconv_t>(-1)) {
        Fail("this system can't read Shift-JIS (no CP932 converter)");
    }
    Pair   pair;
    char   bytes[2] = {static_cast<char>(lead), static_cast<char>(trail)};
    char   utf8[8];
    char  *in = bytes;
    char  *out = utf8;
    size_t in_left = 2;
    size_t out_left = sizeof(utf8);
    iconv(converters.decode, nullptr, nullptr, nullptr, nullptr);
    if (iconv(converters.decode, &in, &in_left, &out, &out_left) == static_cast<size_t>(-1) || in_left != 0) {
        return pair;
    }
    pair.decoded = true;
    pair.utf8.assign(utf8, out - utf8);
    char   back[4];
    char  *again = pair.utf8.data();
    char  *into = back;
    size_t again_left = pair.utf8.size();
    size_t into_left = sizeof(back);
    iconv(converters.encode, nullptr, nullptr, nullptr, nullptr);
    pair.round_trips = iconv(converters.encode, &again, &again_left, &into, &into_left) != static_cast<size_t>(-1) && again_left == 0 &&
                       into == back + 2 && std::memcmp(back, bytes, 2) == 0;
    return pair;
}
#endif

// Shift-JIS to UTF-8 as the Encoding Standard decodes it, and whether the text encodes back to exactly these bytes: a game string
// that doesn't keeps its bytes beside its text.
std::pair<std::string, bool> DecodeShiftJis(std::span<const unsigned char> bytes) {
    std::string text;
    bool        exact = true;
    for (std::size_t i = 0; i < bytes.size(); i++) {
        const unsigned char byte = bytes[i];
        if (byte <= 0x80) {
            PutUtf8(text, byte);
            continue;
        }
        if (byte >= 0xA1 && byte <= 0xDF) {
            PutUtf8(text, 0xFF61 + (byte - 0xA1));
            continue;
        }
        if (!((byte >= 0x81 && byte <= 0x9F) || (byte >= 0xE0 && byte <= 0xFC))) {
            PutUtf8(text, 0xFFFD);
            exact = false;
            continue;
        }
        if (i + 1 >= bytes.size()) {
            PutUtf8(text, 0xFFFD);
            exact = false;
            continue;
        }
        const unsigned char trail = bytes[i + 1];
        const bool          trail_valid = (trail >= 0x40 && trail <= 0x7E) || (trail >= 0x80 && trail <= 0xFC);
        if (trail_valid) {
            const unsigned pointer = (byte - (byte < 0xA0 ? 0x81 : 0xC1)) * 188 + trail - (trail < 0x7F ? 0x40 : 0x41);
            if (pointer >= 8836 && pointer <= 10715) {
                // The user-defined rows decode to the private use area, which doesn't encode back.
                PutUtf8(text, 0xE000 + (pointer - 8836));
                exact = false;
                i++;
                continue;
            }
            const Pair pair = CodePage932(byte, trail);
            if (pair.decoded) {
                text += pair.utf8;
                // The NEC-selected IBM rows (0xED, 0xEE) encode back elsewhere.
                exact = exact && pair.round_trips && byte != 0xED && byte != 0xEE;
                i++;
                continue;
            }
        }
        // An undecodable pair: an ASCII trail byte is read again on its own.
        PutUtf8(text, 0xFFFD);
        exact = false;
        if (trail >= 0x80) {
            i++;
        }
    }
    return {text, exact};
}

std::string Hex(std::span<const unsigned char> bytes) {
    constexpr char kDigits[] = "0123456789abcdef";
    std::string    out;
    for (const unsigned char byte : bytes) {
        out += kDigits[byte >> 4];
        out += kDigits[byte & 15];
    }
    return out;
}

Json StringArgument(std::string_view raw) {
    const std::span<const unsigned char> bytes(reinterpret_cast<const unsigned char *>(raw.data()), raw.size());
    auto [text, exact] = DecodeShiftJis(bytes);
    Json argument = {{"type", "string"}, {"value", std::move(text)}};
    if (!exact) {
        argument["game_bytes"] = Hex(bytes);
    }
    return argument;
}

// ---- Configurations and cloth files ----

enum class Kind { String, Integer, Float };

struct Command {
    std::string_view  name;
    std::vector<Kind> args;
};

// ReadInfo's commands, in its table's order.
const std::vector<Command> kCharacter = {
    {"VERTEX_ANIME", {Kind::Integer}},
    {"SHADOW_VERTEX_ANIME", {Kind::Integer}},
    {"MODEL", {Kind::String}},
    {"SHADOW_MODEL", {Kind::String}},
    {"MOTION", {Kind::Integer, Kind::String, Kind::String, Kind::String}},
    {"SHADOW_MOTION", {Kind::String, Kind::String, Kind::String}},
    {"KEY", {Kind::Integer, Kind::Integer, Kind::Float}},
    {"KEY_START", {Kind::Integer}},
    {"MOTION_END", {}},
    {"CLOTH", {Kind::String}},
    {"BODY_SIZE", {Kind::Float, Kind::Float, Kind::Float}},
    {"ALLOC_MDT", {Kind::String}},
    {"ALLOC_DBUFF", {Kind::String}},
    {"ALLOC_SHADOW_MDT", {Kind::String}},
    {"ALLOC_SHADOW_DBUFF", {Kind::String}},
    {"IMG", {Kind::Integer, Kind::String}},
    {"IMG_END", {}},
    {"FOOT", {Kind::Float, Kind::Float}},
    {"EVENT", {Kind::Float, Kind::Integer, Kind::Integer}},
};

// The texture animator's tags, which the game's script interpreter reads from the same file.
const std::vector<Command> kTextureAnimation = {
    {"TEX_ANIME", {Kind::Integer, Kind::Integer}},
    {"TEX_ANIME_DATA",
     {Kind::String, Kind::Integer, Kind::Integer, Kind::Integer, Kind::Integer, Kind::String, Kind::Integer, Kind::Integer, Kind::Integer,
      Kind::Integer}},
    {"TEX_ANIME_DATA2",
     {Kind::String, Kind::Integer, Kind::Integer, Kind::Integer, Kind::Integer, Kind::String, Kind::Integer, Kind::Integer, Kind::Integer,
      Kind::Integer, Kind::Integer, Kind::Integer, Kind::Integer, Kind::Integer}},
    {"TEX_SCROLL_DATA",
     {Kind::String, Kind::Integer, Kind::Integer, Kind::Integer, Kind::Integer, Kind::String, Kind::Integer, Kind::Integer, Kind::Float,
      Kind::Float, Kind::Integer, Kind::Integer}},
    {"TEX_ANIME_END", {}},
};

// InitCloth's commands.
const std::vector<Command> kCloth = {
    {"SIZE", {Kind::Integer, Kind::Integer}},
    {"FRAME", {Kind::String}},
    {"NORMAL", {Kind::Float}},
    {"FOLLOW", {Kind::Float, Kind::Float, Kind::Float}},
    {"K", {Kind::Float, Kind::Float, Kind::Float}},
    {"WINDEFFECT", {Kind::Float}},
    {"GRAVITY", {Kind::Float, Kind::Float, Kind::Float}},
    {"POLYDIV", {Kind::String}},
    {"BOUND",
     {Kind::String, Kind::Float, Kind::Float, Kind::Float, Kind::Float, Kind::Float, Kind::Float, Kind::Float, Kind::Float, Kind::Float,
      Kind::Float, Kind::Float, Kind::Float, Kind::Float}},
};

// Which of the game's readers: ReadInfo's, InitCloth's (each a word at a time) or the script interpreter's (commas between arguments).
enum class Reader { Character, Cloth, Interpreter };

bool Space(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

// Comments blanked as the game's PreProcess does before reading a configuration.
std::string WithoutComments(std::string_view raw) {
    std::string text(raw);
    const auto  at = [&](std::size_t i) { return i < text.size() ? text[i] : '\0'; };
    std::size_t i = 0;
    while (i < text.size()) {
        if (at(i) == '/' && at(i + 1) == '/') {
            while (i < text.size() && text[i] != '\n' && text[i] != '\r') {
                text[i++] = ' ';
            }
        }
        if (at(i) == '/' && at(i + 1) == '*') {
            while (i < text.size()) {
                if (at(i) == '*' && at(i + 1) == '/') {
                    text[i] = ' ';
                    text[i + 1] = ' ';
                    break;
                }
                text[i++] = ' ';
            }
            continue;
        }
        i++;
    }
    return text;
}

// A KEY line's comment names its action (`KEY 10, 20, 0.05 //立ち 0`): the comment without the blanks around it and the action's number
// after it. Walked a Shift-JIS character at a time, since a double-byte character's second byte can look like ASCII.
std::string KeyName(std::string_view raw, std::size_t keyword) {
    const std::size_t      line_end = std::min(raw.find_first_of("\r\n", keyword), raw.size());
    const std::string_view line = raw.substr(keyword, line_end - keyword);
    const std::size_t      slash = line.find("//");
    if (slash == std::string_view::npos) {
        return {};
    }
    const std::string_view   comment = line.substr(slash + 2);
    std::vector<std::size_t> starts;
    for (std::size_t i = 0; i < comment.size();) {
        starts.push_back(i);
        const auto lead = static_cast<unsigned char>(comment[i]);
        i += (lead >= 0x81 && lead <= 0x9F) || (lead >= 0xE0 && lead <= 0xFC) ? 2 : 1;
    }
    const auto blank = [&](std::size_t c) {
        const std::size_t at = starts[c];
        return comment[at] == ' ' || comment[at] == '\t' || comment.substr(at, 2) == "\x81\x40"; // or an ideographic space
    };
    const auto digit = [&](std::size_t c) {
        const std::size_t at = starts[c];
        const auto        a = static_cast<unsigned char>(comment[at]);
        const auto        b = at + 1 < comment.size() ? static_cast<unsigned char>(comment[at + 1]) : 0;
        return (a >= '0' && a <= '9') || (a == 0x82 && b >= 0x4F && b <= 0x58); // or a full-width one
    };
    std::size_t first = 0;
    std::size_t end = starts.size();
    while (first < end && blank(first)) {
        first++;
    }
    while (end > first && blank(end - 1)) {
        end--;
    }
    std::size_t number = end;
    while (number > first && digit(number - 1)) {
        number--;
    }
    if (number < end && (number == first || blank(number - 1))) {
        end = number;
        while (end > first && blank(end - 1)) {
            end--;
        }
    }
    if (first == end) {
        return {};
    }
    const std::size_t stop = end < starts.size() ? starts[end] : comment.size();
    return std::string(comment.substr(starts[first], stop - starts[first]));
}

class Words {
public:
    Words(std::string_view text, Reader reader) : text_(text), reader_(reader) {}

    bool SkipSpace() {
        while (at_ < text_.size() && Space(text_[at_])) {
            at_++;
        }
        return at_ < text_.size();
    }

    bool Next(std::string &word, std::size_t &start) {
        if (!SkipSpace()) {
            return false;
        }
        start = at_;
        word.clear();
        while (at_ < text_.size() && !Space(text_[at_])) {
            word += text_[at_++];
        }
        // ReadInfo takes a word the file's end cuts short; the others don't.
        if (at_ == text_.size() && reader_ != Reader::Character) {
            return false;
        }
        at_ = std::min(at_ + 1, text_.size());
        return true;
    }

    // A command's arguments; false where the file ends first, and the game runs nothing.
    bool Arguments(const std::vector<Kind> &kinds, Json &args) {
        if (kinds.empty()) {
            return true;
        }
        if (!SkipSpace()) {
            return false;
        }
        for (const Kind kind : kinds) {
            if (!SkipSpace()) {
                return false;
            }
            if (reader_ == Reader::Interpreter && text_[at_] == ',') {
                at_++;
                if (!SkipSpace()) {
                    return false;
                }
            }
            std::string token;
            for (;;) {
                if (at_ >= text_.size()) {
                    return false;
                }
                const char c = text_[at_++];
                if (c == ',' || Space(c)) {
                    break;
                }
                token += c;
            }
            if (!Argument(kind, token, args)) {
                // The game stops reading the command at an argument it can't read.
                args.push_back({{"type", "invalid"}, {"value", nullptr}});
                return true;
            }
        }
        return true;
    }

private:
    bool Argument(Kind kind, const std::string &token, Json &args) const {
        switch (kind) {
            case Kind::String: {
                if (token.empty() || token[0] != '"') {
                    return false;
                }
                const std::size_t close = token.find('"', 1);
                if (close == std::string::npos) {
                    return false;
                }
                args.push_back(StringArgument(std::string_view(token).substr(1, close - 1)));
                return true;
            }
            case Kind::Integer:
                for (const char c : token) {
                    if ((c < '0' || c > '9') && !(reader_ == Reader::Interpreter && c == '-')) {
                        return false;
                    }
                }
                args.push_back({{"type", "int"}, {"value", static_cast<int>(std::strtol(token.c_str(), nullptr, 10))}});
                return true;
            case Kind::Float: {
                for (const char c : token) {
                    if ((c < '0' || c > '9') && c != '.' && c != '-') {
                        return false;
                    }
                }
                // The value as the shortest text of the float the game reads, read back as a double: what the data has always kept.
                const float       value = static_cast<float>(std::strtod(token.c_str(), nullptr));
                const std::string text = std::format("{}", value);
                args.push_back({{"type", "float"}, {"value", std::strtod(text.c_str(), nullptr)}});
                return true;
            }
        }
        return false;
    }

    std::string_view text_;
    Reader           reader_;
    std::size_t      at_ = 0;
};

struct Found {
    std::size_t at;
    Json        command;
};

std::vector<Found> Commands(std::string_view raw, std::string_view text, const std::vector<Command> &table, Reader reader) {
    std::vector<Found> found;
    Words              words(text, reader);
    std::string        word;
    std::size_t        start = 0;
    while (words.Next(word, start)) {
        const auto command = std::ranges::find(table, word, &Command::name);
        if (command == table.end()) {
            continue;
        }
        Json args = Json::array();
        // KEY's name comes first, from its comment, as Dark Cloud 2's KEY gives it: name, start, end, step.
        if (command->name == "KEY") {
            const std::string name = KeyName(raw, start);
            if (name.empty()) {
                args.push_back({{"type", "none"}});
            } else {
                args.push_back(StringArgument(name));
            }
        }
        if (!words.Arguments(command->args, args)) {
            break;
        }
        found.push_back({start, {{"command", std::string(command->name)}, {"args", std::move(args)}}});
    }
    return found;
}

bool EndsFolded(std::string_view text, std::string_view suffix) {
    if (text.size() < suffix.size()) {
        return false;
    }
    for (std::size_t i = 0; i < suffix.size(); i++) {
        char c = text[text.size() - suffix.size() + i];
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
        if (c != suffix[i]) {
            return false;
        }
    }
    return true;
}

// ---- Compiled scripts ----

std::int32_t ScriptWord(std::span<const unsigned char> b, std::size_t at) {
    if (at > b.size() || b.size() - at < 4) {
        Fail("a script word past the end");
    }
    return static_cast<std::int32_t>(Word(b, at));
}

std::size_t Offset(std::int32_t value) {
    if (value < 0) {
        Fail("a negative script offset");
    }
    return static_cast<std::size_t>(value);
}

struct Instruction {
    std::size_t  at = 0;
    std::int32_t op = 0;
    std::int32_t a1 = 0;
    std::int32_t a2 = 0;
};

// Where a function's code starts, from its block (where its code is, then its frame: locals at 8, arguments at 12).
std::size_t FunctionStart(std::span<const unsigned char> b, std::size_t code, std::size_t block) {
    if (block < 28 || block % 4 != 0) {
        Fail("a script function's block is misplaced");
    }
    const std::int32_t locals = ScriptWord(b, block + 8);
    const std::int32_t args = ScriptWord(b, block + 12);
    if (args < 0 || args > locals) {
        Fail("a script function's frame is wrong");
    }
    const std::size_t at = code + Offset(ScriptWord(b, block));
    if (at % 4 != 0) {
        Fail("a script function's code is unaligned");
    }
    return at;
}

// A function's instructions from its first: it ends at a return past the farthest jump into it.
std::vector<Instruction> FunctionCode(std::span<const unsigned char> b, std::size_t code, std::size_t at) {
    std::size_t              farthest = at;
    std::vector<Instruction> out;
    for (;;) {
        const Instruction insn{at, ScriptWord(b, at), ScriptWord(b, at + 4), ScriptWord(b, at + 8)};
        if (insn.op < 1 || insn.op > 30) {
            Fail("not a script instruction");
        }
        if (insn.op >= 16 && insn.op <= 18) {
            const std::size_t target = code + Offset(insn.a1);
            if (target % 4 != 0 || target + 12 > b.size()) {
                Fail("a script jump out of range");
            }
            farthest = std::max(farthest, target);
        }
        if (insn.op == 19 && code + Offset(insn.a2) + 16 > b.size()) {
            Fail("a script call out of range");
        }
        out.push_back(insn);
        at += 12;
        if ((insn.op == 15 || insn.op == 27) && at > farthest) {
            break;
        }
    }
    return out;
}

struct Decoded {
    std::size_t                           code = 0;
    std::vector<std::vector<Instruction>> functions;
};

// Every function: the entry, the program table's, those they call, then any other whole function found in the code.
Decoded Decode(std::span<const unsigned char> b) {
    if (b.size() < 28 || !(std::memcmp(b.data(), "SB2", 3) == 0 || std::memcmp(b.data(), "STB", 3) == 0)) {
        Fail("not a compiled script");
    }
    Decoded           decoded;
    const std::size_t code = Offset(ScriptWord(b, 8));
    const std::size_t program = Offset(ScriptWord(b, 12));
    const std::size_t count = Offset(ScriptWord(b, 16));
    if (code < 28 || code >= b.size() || code % 4 != 0 || program < 28 || count > 4096 || program + count * 8 > b.size()) {
        Fail("a compiled script's sections are wrong");
    }
    decoded.code = code;
    std::vector<std::size_t> todo = {Offset(ScriptWord(b, 4))};
    for (std::size_t i = 0; i < count; i++) {
        todo.push_back(Offset(ScriptWord(b, program + i * 8 + 4)));
    }
    std::set<std::size_t> seen;
    // Each function's code is read once, however many blocks name it; a second block naming it gets it again, as each block is a function of
    // its own to the reader of its loads. Those copies are bounded, so a crafted script can't make them quadratic in its size: retail's
    // largest holds about ten thousand instructions in all.
    std::map<std::size_t, std::size_t> starts; // where each function's code starts, to which of the functions it is
    std::size_t                        instructions = 0;
    constexpr std::size_t              kMostInstructions = std::size_t{1} << 20;
    const auto again = [&](std::size_t start) {
        const auto found = starts.find(start);
        if (found == starts.end()) {
            return false;
        }
        std::vector<Instruction> copy = decoded.functions[found->second];
        instructions += copy.size();
        if (instructions > kMostInstructions) {
            Fail("a compiled script names its functions more than {} instructions' worth", kMostInstructions);
        }
        decoded.functions.push_back(std::move(copy));
        return true;
    };
    const auto keep = [&](std::size_t start, std::vector<Instruction> function) {
        instructions += function.size();
        if (instructions > kMostInstructions) {
            Fail("a compiled script names its functions more than {} instructions' worth", kMostInstructions);
        }
        starts.emplace(start, decoded.functions.size());
        decoded.functions.push_back(std::move(function));
    };
    std::vector<bool> covered(b.size(), false);
    for (std::size_t next = 0; next < todo.size(); next++) {
        const std::size_t block = todo[next];
        if (!seen.insert(block).second) {
            continue;
        }
        const std::size_t start = FunctionStart(b, code, block);
        if (again(start)) { // what it calls is already to do
            continue;
        }
        std::vector<Instruction> function = FunctionCode(b, code, start);
        for (const Instruction &insn : function) {
            if (insn.op == 19) {
                todo.push_back(code + Offset(insn.a2));
            }
        }
        std::fill(covered.begin() + function.front().at, covered.begin() + function.back().at + 12, true);
        keep(start, std::move(function));
    }
    for (std::size_t at = code; at + 0x38 + 12 <= b.size(); at += 4) {
        if (static_cast<std::size_t>(ScriptWord(b, at)) != at - code + 0x38 || covered[at] || seen.contains(at)) {
            continue;
        }
        const std::int32_t locals = ScriptWord(b, at + 8);
        const std::int32_t args = ScriptWord(b, at + 12);
        const std::int32_t first = ScriptWord(b, at + 0x38);
        if (args < 0 || args > locals || locals >= 256 || first < 1 || first > 30) {
            continue;
        }
        std::size_t start = 0;
        try {
            start = FunctionStart(b, code, at);
        } catch (const Failure &) {
            continue;
        }
        if (starts.contains(start)) {
            seen.insert(at);
            again(start);
            at = decoded.functions.back().back().at + 8;
            continue;
        }
        std::vector<Instruction> function;
        try {
            function = FunctionCode(b, code, start);
        } catch (const Failure &) {
            continue;
        }
        seen.insert(at);
        std::fill(covered.begin() + function.front().at, covered.begin() + function.back().at + 12, true);
        at = function.back().at + 8;
        keep(start, std::move(function));
    }
    return decoded;
}

// The string a push-string instruction names, to its terminating zero.
std::string_view Literal(std::span<const unsigned char> b, std::size_t code, std::int32_t offset) {
    const std::size_t at = code + Offset(offset);
    if (at > b.size()) {
        Fail("a script string out of range");
    }
    const void *end = std::memchr(b.data() + at, 0, b.size() - at);
    if (end == nullptr) {
        Fail("a script string without its end");
    }
    return {reinterpret_cast<const char *>(b.data() + at), static_cast<std::size_t>(static_cast<const unsigned char *>(end) - (b.data() + at))};
}

bool Ascii(std::string_view text) {
    return std::ranges::all_of(text, [](char c) { return static_cast<unsigned char>(c) < 0x80; });
}

std::string Normalized(std::string_view value) {
    std::string text;
    for (const char c : value) {
        text += c == '\\' ? '/' : (c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c);
    }
    if (const std::size_t colon = text.find(':'); colon != std::string::npos) {
        text.erase(0, colon + 1);
    }
    text.erase(0, std::min(text.find_first_not_of('/'), text.size()));
    while (text.ends_with(";1")) {
        text.resize(text.size() - 2);
    }
    return text;
}

// What a stack slot holds, as far as finding constant loads needs.
struct Slot {
    enum class Kind { Integer, String, Global, GlobalAddress, Unknown } kind = Kind::Unknown;
    std::int64_t value = 0;
};

constexpr std::int32_t kLoadCharacter = 9; // _LOAD_CHARA's event extension
constexpr std::int32_t kLoadMotion = 19;   // _LOAD_MOTION's
constexpr std::int32_t kGlobal = 0x40;     // a global slot's address mode

// Runs every instruction's effect on the stack, reporting stores into globals and event extension calls.
template <class Store, class Extension>
void Simulate(std::span<const unsigned char> b, const Decoded &decoded, Store store, Extension extension) {
    for (const std::vector<Instruction> &function : decoded.functions) {
        std::vector<Slot> stack;
        const auto        pop = [&] {
            Slot slot;
            if (!stack.empty()) {
                slot = stack.back();
                stack.pop_back();
            }
            return slot;
        };
        for (const Instruction &insn : function) {
            switch (insn.op) {
                case 1:
                case 2:
                    if (insn.a2 == 2 || insn.a2 == 4 || insn.a2 == 16 || insn.a2 == 32) {
                        pop();
                    }
                    if (insn.a2 == kGlobal) {
                        stack.push_back({insn.op == 1 ? Slot::Kind::Global : Slot::Kind::GlobalAddress, insn.a1});
                    } else {
                        stack.push_back({});
                    }
                    break;
                case 3:
                    if (insn.a1 == 1) {
                        stack.push_back({Slot::Kind::Integer, insn.a2});
                    } else if (insn.a1 == 3 && insn.a2 >= 0) {
                        stack.push_back({Slot::Kind::String, insn.a2});
                    } else {
                        stack.push_back({});
                    }
                    break;
                case 4:
                case 20: pop(); break;
                case 5: {
                    const Slot value = pop();
                    if (!stack.empty()) {
                        const Slot target = pop();
                        if (target.kind == Slot::Kind::GlobalAddress) {
                            store(static_cast<std::int32_t>(target.value), value);
                        }
                    }
                    stack.push_back(value);
                    break;
                }
                case 6:
                case 7:
                case 8:
                case 9:
                case 10:
                case 14:
                case 24:
                case 25:
                    pop();
                    pop();
                    stack.push_back({});
                    break;
                case 11:
                case 12:
                case 13:
                case 26:
                case 29:
                case 30:
                    pop();
                    stack.push_back({});
                    break;
                case 15:
                case 16:
                case 17:
                case 18:
                case 27: stack.clear(); break;
                case 19: {
                    const std::size_t args = Offset(ScriptWord(b, decoded.code + Offset(insn.a2) + 12));
                    stack.resize(stack.size() - std::min(args, stack.size()));
                    stack.push_back({});
                    break;
                }
                case 21: {
                    const std::size_t count = Offset(insn.a1);
                    if (count > stack.size()) {
                        stack.clear();
                        break;
                    }
                    const std::size_t start = stack.size() - count;
                    extension(function, insn, std::span<const Slot>(stack).subspan(start));
                    stack.resize(start);
                    break;
                }
                default: break;
            }
        }
    }
}

} // namespace

std::optional<Json> ReadProfile(std::string_view alias, std::span<const unsigned char> data) {
    const std::string_view raw(reinterpret_cast<const char *>(data.data()), data.size());
    std::vector<Found>     found;
    if (EndsFolded(alias, ".clo")) {
        found = Commands(raw, raw, kCloth, Reader::Cloth);
    } else if (EndsFolded(alias, ".cfg")) {
        const std::string text = WithoutComments(raw);
        found = Commands(raw, text, kCharacter, Reader::Character);
        if (!std::ranges::any_of(found, [](const Found &f) { return f.command["command"] == "MODEL" || f.command["command"] == "MOTION"; })) {
            return std::nullopt;
        }
        for (Found &tag : Commands(raw, text, kTextureAnimation, Reader::Interpreter)) {
            found.push_back(std::move(tag));
        }
        std::ranges::stable_sort(found, {}, &Found::at);
    } else {
        return std::nullopt;
    }
    Json commands = Json::array();
    for (Found &f : found) {
        commands.push_back(std::move(f.command));
    }
    return Json{{"schema_version", 1}, {"commands", std::move(commands)}};
}

bool IsCompiledScript(std::span<const unsigned char> bytes) {
    if (bytes.size() < 4 || !(std::memcmp(bytes.data(), "SB2\0", 4) == 0 || std::memcmp(bytes.data(), "STB\0", 4) == 0)) {
        return false;
    }
    try {
        const Decoded decoded = Decode(bytes);
        for (const auto &function : decoded.functions) {
            for (const Instruction &insn : function) {
                if (insn.op == 3 && insn.a1 == 3) {
                    Literal(bytes, decoded.code, insn.a2);
                }
            }
        }
        return true;
    } catch (const Failure &) {
        return false;
    }
}

std::vector<ActorLoad> ActorLoads(std::span<const unsigned char> b) {
    const Decoded decoded = Decode(b);
    // The constants stored into each global slot; none once anything else is.
    std::map<std::int32_t, std::optional<std::set<std::int32_t>>> globals;
    Simulate(
        b, decoded,
        [&](std::int32_t slot, const Slot &value) {
            auto [entry, added] = globals.try_emplace(slot, std::set<std::int32_t>{});
            if (entry->second && value.kind == Slot::Kind::Integer) {
                entry->second->insert(static_cast<std::int32_t>(value.value));
            } else {
                entry->second.reset();
            }
        },
        [](const std::vector<Instruction> &, const Instruction &, std::span<const Slot>) {});
    std::vector<ActorLoad> loads;
    Simulate(
        b, decoded, [](std::int32_t, const Slot &) {},
        [&](const std::vector<Instruction> &function, const Instruction &insn, std::span<const Slot> args) {
            if (args.empty() || args[0].kind != Slot::Kind::Integer) {
                return;
            }
            bool motion = false;
            if (args[0].value == kLoadCharacter && (args.size() == 5 || args.size() == 6)) {
                motion = false;
            } else if (args[0].value == kLoadMotion && args.size() == 5) {
                motion = true;
            } else {
                return;
            }
            if (args[2].kind != Slot::Kind::String) {
                return;
            }
            std::set<std::int32_t>      actors;
            std::optional<std::int32_t> global;
            if (args[4].kind == Slot::Kind::Integer) {
                actors.insert(static_cast<std::int32_t>(args[4].value));
            } else if (args[4].kind == Slot::Kind::Global) {
                const auto found = globals.find(static_cast<std::int32_t>(args[4].value));
                if (found == globals.end() || !found->second) {
                    return;
                }
                actors = *found->second;
                global = static_cast<std::int32_t>(args[4].value);
            } else {
                return;
            }
            const std::string_view text = Literal(b, decoded.code, static_cast<std::int32_t>(args[2].value));
            if (!Ascii(text)) {
                return;
            }
            const std::string path = Normalized(text);
            for (const std::int32_t actor : actors) {
                loads.push_back({function.front().at, insn.at, motion, path, actor, global});
            }
        });
    return loads;
}

std::set<std::string> StringLiterals(std::span<const unsigned char> b) {
    const Decoded         decoded = Decode(b);
    std::set<std::string> out;
    for (const auto &function : decoded.functions) {
        for (const Instruction &insn : function) {
            if (insn.op == 3 && insn.a1 == 3) {
                const std::string_view text = Literal(b, decoded.code, insn.a2);
                if (Ascii(text)) {
                    out.insert(Normalized(text));
                }
            }
        }
    }
    return out;
}

} // namespace noktus::convert
