// JSON: round-trip of every value kind, a comma locale that changes nothing, and the
// rejections the report reader relies on. No clock and no duration.

#include <gtest/gtest.h>

#include <patick/json.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <locale>
#include <string>
#include <string_view>

namespace {

struct comma_numpunct : std::numpunct<char> {
protected:
    char do_decimal_point() const override { return ','; }
    char do_thousands_sep() const override { return '.'; }
    std::string do_grouping() const override { return "\3"; }
};

/// Installs a global locale for the duration of one test and puts the old one back.
class global_locale {
public:
    explicit global_locale(const std::locale& replacement)
        : previous_(std::locale::global(replacement)) {}
    ~global_locale() { std::locale::global(previous_); }

    global_locale(const global_locale&) = delete;
    global_locale& operator=(const global_locale&) = delete;

private:
    std::locale previous_;
};

void expect_error(std::string_view text, patick::json::parse_error expected) {
    const patick::json::parse_result parsed = patick::json::parse(text);
    EXPECT_FALSE(static_cast<bool>(parsed)) << text;
    EXPECT_TRUE(parsed.error == expected) << text << " offset " << parsed.offset;
}

}  // namespace

TEST(Json, RoundTripsEveryValueKind) {
    using patick::json::array;
    using patick::json::object;
    using patick::json::value;

    const object members{
        {"null", value()},
        {"true", value(true)},
        {"false", value(false)},
        {"integer", value(-42)},
        {"big", value(9'000'000'000ll)},
        {"real", value(0.5)},
        {"text", value("a b")},
        {"empty", value("")},
        {"array", array{value(1), value(2), value()}},
        {"object", object{{"nested", value(3)}}},
    };
    const value document(members);
    const std::string text = patick::json::dump(document);
    EXPECT_EQ(text,
              "{\"null\":null,\"true\":true,\"false\":false,\"integer\":-42,"
              "\"big\":9000000000,"
              "\"real\":0.5,\"text\":\"a b\",\"empty\":\"\",\"array\":[1,2,null],"
              "\"object\":{\"nested\":3}}");

    const patick::json::parse_result parsed = patick::json::parse(text);
    ASSERT_TRUE(static_cast<bool>(parsed)) << "offset " << parsed.offset;
    EXPECT_EQ(patick::json::dump(parsed.document), text);
}

// A value past int64 keeps its magnitude as a double, not as a wrong integer.
TEST(Json, AnIntegerPastInt64ReadsBackAsAReal) {
    const patick::json::parse_result parsed = patick::json::parse("18446744073709551615");
    ASSERT_TRUE(static_cast<bool>(parsed));
    EXPECT_TRUE(parsed.document.is_real());

    double number = 0.0;
    ASSERT_TRUE(patick::json::as_double(parsed.document, number));
    EXPECT_DOUBLE_EQ(number, 1.8446744073709552e19);
}

TEST(Json, EscapesControlsAndKeepsUtf8Bytes) {
    std::string source = "a\"b\\c\b\f\n\r\td";
    source.push_back('\x01');
    source.push_back('\x1f');
    source += "\xC3\xA9";              // e acute, two bytes
    source += "\xE2\x82\xAC";          // euro sign, three bytes
    source += "\xF0\x9F\x99\x82";      // slightly smiling face, four bytes

    const std::string expected =
        "\"a\\\"b\\\\c\\b\\f\\n\\r\\td\\u0001\\u001f"
        "\xC3\xA9\xE2\x82\xAC\xF0\x9F\x99\x82\"";

    EXPECT_EQ(patick::json::dump(patick::json::value(source)), expected);

    const patick::json::parse_result parsed = patick::json::parse(expected);
    ASSERT_TRUE(static_cast<bool>(parsed)) << "offset " << parsed.offset;
    std::string restored;
    ASSERT_TRUE(patick::json::as_string(parsed.document, restored));
    EXPECT_EQ(restored, source);
}

TEST(Json, DecodesUnicodeEscapesAndSurrogatePairs) {
    const patick::json::parse_result two_byte = patick::json::parse("\"\\u00e9\"");
    ASSERT_TRUE(static_cast<bool>(two_byte));
    EXPECT_EQ(two_byte.document.text(), "\xC3\xA9");

    const patick::json::parse_result pair = patick::json::parse("\"\\ud83d\\ude42\"");
    ASSERT_TRUE(static_cast<bool>(pair));
    EXPECT_EQ(pair.document.text(), "\xF0\x9F\x99\x82");

    const patick::json::parse_result slash = patick::json::parse("\"a\\/b\"");
    ASSERT_TRUE(static_cast<bool>(slash));
    EXPECT_EQ(slash.document.text(), "a/b");
}

TEST(Json, AnIntegralDoubleWritesShortAndReadsBack) {
    // Shortest round-trip: an integral double loses the ".0" and a zero exponent.
    EXPECT_EQ(patick::json::dump(patick::json::value(8.0)), "8");
    EXPECT_EQ(patick::json::dump(patick::json::value(4096.0)), "4096");

    const patick::json::parse_result parsed = patick::json::parse(
        patick::json::dump(patick::json::value(8.0)));
    ASSERT_TRUE(static_cast<bool>(parsed));
    double number = 0.0;
    ASSERT_TRUE(patick::json::as_double(parsed.document, number));
    EXPECT_DOUBLE_EQ(number, 8.0);
}

// The shortest round-trip form has to survive the reader bit for bit.
TEST(Json, ADoubleRoundTripsExactly) {
    const double values[] = {0.1, 0.02, 0.05, 1.0 / 3.0, 1e-9, 1e21, 1234.5678};
    for (const double value : values) {
        const std::string text = patick::json::dump(patick::json::value(value));
        const patick::json::parse_result parsed = patick::json::parse(text);
        ASSERT_TRUE(static_cast<bool>(parsed)) << text;
        double restored = 0.0;
        ASSERT_TRUE(patick::json::as_double(parsed.document, restored)) << text;
        EXPECT_EQ(restored, value) << text;
    }
}

TEST(Json, ANonFiniteDoubleWritesNull) {
    EXPECT_EQ(patick::json::dump(patick::json::value(std::nan(""))), "null");
    EXPECT_EQ(patick::json::dump(patick::json::value(HUGE_VAL)), "null");
}

TEST(Json, AGlobalCommaLocaleChangesNeitherTheWriterNorTheReader) {
    const global_locale installed(std::locale(std::locale::classic(), new comma_numpunct));
    ASSERT_EQ(std::use_facet<std::numpunct<char>>(std::locale()).decimal_point(), ',');

    EXPECT_EQ(patick::json::dump(patick::json::value(1.5)), "1.5");
    EXPECT_EQ(patick::json::dump(patick::json::value(0.02)), "0.02");

    const patick::json::parse_result parsed = patick::json::parse("1.5");
    ASSERT_TRUE(static_cast<bool>(parsed));
    double number = 0.0;
    ASSERT_TRUE(patick::json::as_double(parsed.document, number));
    EXPECT_DOUBLE_EQ(number, 1.5);

    expect_error("1,5", patick::json::parse_error::trailing_garbage);
}

TEST(Json, AByteThatIsNotUtf8BecomesTheReplacementCharacter) {
    // SMBIOS and argv can carry bytes that are not text; the writer must still emit a document.
    const std::string truncated(1, static_cast<char>(0xC3));
    const std::string dumped = patick::json::dump(patick::json::value(truncated));
    EXPECT_EQ(dumped.size(), 5u);  // quote, U+FFFD in three bytes, quote

    const patick::json::parse_result parsed = patick::json::parse(dumped);
    ASSERT_TRUE(static_cast<bool>(parsed));
    std::string round;
    ASSERT_TRUE(patick::json::as_string(parsed.document, round));
    EXPECT_EQ(round, std::string("\xEF\xBF\xBD"));
}

TEST(Json, RejectsMalformedDocuments) {
    expect_error("{", patick::json::parse_error::unexpected_end);
    expect_error("", patick::json::parse_error::unexpected_end);
    expect_error("   ", patick::json::parse_error::unexpected_end);
    expect_error("{\"a\":}", patick::json::parse_error::unexpected_token);
    expect_error("{\"a\" 1}", patick::json::parse_error::unexpected_token);
    expect_error("{\"a\":1,}", patick::json::parse_error::unexpected_token);
    expect_error("{\"a\":1}{}", patick::json::parse_error::trailing_garbage);
    expect_error("1 2", patick::json::parse_error::trailing_garbage);
    expect_error("{\"a\":1,\"a\":2}", patick::json::parse_error::duplicate_key);
    expect_error("01", patick::json::parse_error::invalid_number);
    expect_error("1.", patick::json::parse_error::unexpected_end);
    expect_error("1.e5", patick::json::parse_error::invalid_number);
    expect_error("+1", patick::json::parse_error::unexpected_token);
    expect_error(".5", patick::json::parse_error::unexpected_token);
    expect_error("-", patick::json::parse_error::unexpected_end);
    expect_error("NaN", patick::json::parse_error::unexpected_token);
    expect_error("Infinity", patick::json::parse_error::unexpected_token);
    expect_error("nul", patick::json::parse_error::unexpected_end);
    expect_error("nulx", patick::json::parse_error::unexpected_token);
    expect_error("[1,]", patick::json::parse_error::unexpected_token);
    expect_error("1e", patick::json::parse_error::unexpected_end);
}

TEST(Json, RejectsMalformedStrings) {
    expect_error("\"abc", patick::json::parse_error::unexpected_end);
    expect_error("\"\\q\"", patick::json::parse_error::invalid_escape);
    expect_error("\"\\u12g4\"", patick::json::parse_error::invalid_escape);
    expect_error("\"\\u12\"", patick::json::parse_error::invalid_escape);
    expect_error("\"\\ud800\"", patick::json::parse_error::invalid_utf8);         // lone high
    expect_error("\"\\udc00\"", patick::json::parse_error::invalid_utf8);         // lone low
    expect_error("\"\\ud800\\u0041\"", patick::json::parse_error::invalid_utf8);  // not a pair
    // A raw newline and a truncated UTF-8 sequence are not text.
    expect_error("\"a\nb\"", patick::json::parse_error::invalid_utf8);
    expect_error(std::string("\"\xC3\""), patick::json::parse_error::invalid_utf8);
    expect_error("\"\xC0\xAF\"", patick::json::parse_error::invalid_utf8);  // overlong
}

TEST(Json, RejectsDepthPastThirtyTwo) {
    const std::string ok = std::string(32, '[') + "0" + std::string(32, ']');
    const patick::json::parse_result parsed = patick::json::parse(ok);
    ASSERT_TRUE(static_cast<bool>(parsed)) << "offset " << parsed.offset;

    expect_error(std::string(33, '[') + "0" + std::string(33, ']'),
                 patick::json::parse_error::too_deep);
    expect_error(std::string(40, '[') + "0" + std::string(40, ']'),
                 patick::json::parse_error::too_deep);
}

TEST(Json, TypedGettersRejectTheWrongType) {
    const patick::json::parse_result parsed =
        patick::json::parse("{\"n\":1,\"r\":1.5,\"s\":\"x\",\"b\":true,\"a\":[],\"o\":{}}");
    ASSERT_TRUE(static_cast<bool>(parsed));
    const patick::json::value& document = parsed.document;

    patick::json::integer integer_value = 0;
    double double_value = 0.0;
    std::string string_value;
    bool boolean_value = false;

    const patick::json::value* number = patick::json::member(document, "n");
    ASSERT_NE(number, nullptr);
    EXPECT_TRUE(patick::json::as_integer(*number, integer_value));
    EXPECT_EQ(integer_value, 1);
    EXPECT_TRUE(patick::json::as_double(*number, double_value));
    EXPECT_DOUBLE_EQ(double_value, 1.0);
    EXPECT_FALSE(patick::json::as_string(*number, string_value));

    const patick::json::value* real = patick::json::member(document, "r");
    ASSERT_NE(real, nullptr);
    EXPECT_FALSE(patick::json::as_integer(*real, integer_value));
    EXPECT_TRUE(patick::json::as_double(*real, double_value));
    EXPECT_DOUBLE_EQ(double_value, 1.5);

    const patick::json::value* text = patick::json::member(document, "s");
    ASSERT_NE(text, nullptr);
    EXPECT_TRUE(patick::json::as_string(*text, string_value));
    EXPECT_EQ(string_value, "x");
    EXPECT_FALSE(patick::json::as_boolean(*text, boolean_value));

    const patick::json::value* flag = patick::json::member(document, "b");
    ASSERT_NE(flag, nullptr);
    EXPECT_TRUE(patick::json::as_boolean(*flag, boolean_value));
    EXPECT_TRUE(boolean_value);

    const patick::json::value* items = patick::json::member(document, "a");
    ASSERT_NE(items, nullptr);
    EXPECT_TRUE(items->is_array());
    EXPECT_TRUE(items->items().empty());

    const patick::json::value* members = patick::json::member(document, "o");
    ASSERT_NE(members, nullptr);
    EXPECT_TRUE(members->is_object());
    EXPECT_TRUE(members->members().empty());

    EXPECT_EQ(patick::json::member(document, "missing"), nullptr);
    EXPECT_EQ(patick::json::member(*number, "n"), nullptr) << "a number has no members";
}

TEST(Json, AnObjectKeepsInsertionOrder) {
    const patick::json::value document(patick::json::object{
        {"z", 1}, {"a", 2}, {"m", 3}});
    EXPECT_EQ(patick::json::dump(document), "{\"z\":1,\"a\":2,\"m\":3}");
}
