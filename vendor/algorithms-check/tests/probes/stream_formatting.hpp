// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// The stream-formatting check: a stream may move text and buffers, and
// anything it would have to format is reported.
namespace std {
template <class C>
class basic_streambuf {};
template <class C>
class basic_string {};
template <class C>
class basic_string_view {};
template <class C>
class basic_ostream {
  public:
    basic_ostream& operator<<(int value);
    basic_ostream& operator<<(double value);
    basic_ostream& operator<<(basic_streambuf<C>* buffer);
    basic_ostream& operator<<(basic_ostream& (*manipulator)(basic_ostream&));
};
template <class C>
basic_ostream<C>& operator<<(basic_ostream<C>& os, const C* text);
template <class C>
basic_ostream<C>& operator<<(basic_ostream<C>& os, C ch);
template <class C>
basic_ostream<C>& operator<<(basic_ostream<C>& os, const basic_string<C>& text);
template <class C>
basic_ostream<C>& operator<<(basic_ostream<C>& os, basic_string_view<C> text);
template <class C>
basic_ostream<C>& endl(basic_ostream<C>& os);
template <class C>
class basic_ofstream : public basic_ostream<C> {};
using ostream   = basic_ostream<char>;
using ofstream  = basic_ofstream<char>;
using string    = basic_string<char>;
using streambuf = basic_streambuf<char>;
} // namespace std

struct point {
    int x;
};
std::ostream& operator<<(std::ostream& os, const point& p);

// Bytes already built: nothing.
void text(std::ostream& os, const std::string& s, std::basic_string_view<char> v, std::streambuf* in) {
    os << "literal" << s << v << 'c';
    os << in;
    const char buffer[4] = "abc";
    os << buffer;
}

void to_file(std::ofstream& out, const std::string& document) { out << document; }

// Formatting: each reported.
void values(std::ostream& os, int n, double d, const point& p) {
    os << n;
    os << "count: " << d;
    os << p;
    os << std::endl<char>;
}

void file_number(std::ofstream& out, int n) { out << n; }

// Marked: nothing.
void marked(std::ostream& os, int n) {
    os << n; // stream formatting: the caller's API takes a std::ostream
}

// A template body is checked once, as written; an operand of dependent type
// may yet be text, and is left alone.
template <class T>
void generic(std::ostream& os, const T& value, int n) {
    os << n;
    os << value;
}
template void generic<point>(std::ostream&, const point&, int);
