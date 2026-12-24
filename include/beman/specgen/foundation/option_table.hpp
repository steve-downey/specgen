// include/beman/specgen/foundation/option_table.hpp               -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// A command's options as one table: each row is an option's spelling, the
// value it takes, the text the usage shows for it, and what it sets. The table
// drives both the scan of the arguments and the usage text, so an option is
// declared once (issue #450).
#ifndef BEMAN_SPECGEN_FOUNDATION_OPTION_TABLE_HPP
#define BEMAN_SPECGEN_FOUNDATION_OPTION_TABLE_HPP

#include <beman/specgen/foundation/fold_left_short.hpp>

#include <algorithm>
#include <cstddef>
#include <expected>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace beman::specgen::foundation {

/// One option of a command whose settings are a `T`.
template <class T>
struct option {
    /// What sets the option from its value, or from nothing for a flag. An
    /// error is the message, without the program's name.
    using setter = std::expected<void, std::string> (*)(T&, std::string_view);

    std::string_view spelling;        ///< `-o`, `--in-place`
    std::string_view alias;           ///< a second spelling, `--help` for `-h`; usually none
    std::string_view value;           ///< `<file>`; empty for a flag
    std::string_view help;            ///< the usage text, one line or several
    setter           set = nullptr;   ///< null: the scan stops, and the caller handles it (`--help`)
};

/// Why a scan of the arguments stopped before their end.
struct option_stop {
    /// The row's spelling, for an option the table leaves to the caller;
    /// empty for an error.
    std::string_view handled_by_caller;
    std::string      message;            ///< the error, without the program's name
    bool             show_usage = false; ///< whether the usage text follows the message
};

/// What a scan of the arguments found.
template <class T>
struct parsed_options {
    T                        options;
    std::vector<std::string> positional; ///< the arguments that are not options, in order
};

namespace option_table_detail {

template <class T>
struct scan {
    parsed_options<T> parsed;
    const option<T>*  awaiting = nullptr; // the option the next argument is the value of
};

} // namespace option_table_detail

/// Scans @p args against @p table, starting from @p initial.
///
/// An argument that is a row's spelling or alias sets that row: a flag at
/// once, and an option with a value from the argument after it, whatever
/// that is. Any other argument is positional unless it is empty or starts
/// with `-`, which is an unknown option. The scan stops at the first error,
/// and at the first option whose row has no setter.
template <class T>
std::expected<parsed_options<T>, option_stop>
parse_options(std::span<const option<T>> table, std::span<const std::string> args, T initial) {
    using state = option_table_detail::scan<T>;
    using step  = std::expected<state, option_stop>;
    const auto set = [](state s, const option<T>& row, std::string_view value) -> step {
        if (auto done = row.set(s.parsed.options, value); !done)
            return std::unexpected(option_stop{{}, std::move(done).error(), false});
        return s;
    };
    return fold_left_short(args,
                           state{{std::move(initial), {}}, nullptr},
                           [&](state s, const std::string& arg) -> step {
                               if (const option<T>* awaiting = std::exchange(s.awaiting, nullptr))
                                   return set(std::move(s), *awaiting, arg);
                               const auto row = std::ranges::find_if(table, [&](const option<T>& o) {
                                   return arg == o.spelling || (!o.alias.empty() && arg == o.alias);
                               });
                               if (row == table.end()) {
                                   if (arg.empty() || arg.front() == '-')
                                       return std::unexpected(
                                           option_stop{{}, std::format("unknown option '{}'", arg), true});
                                   s.parsed.positional.push_back(arg);
                                   return s;
                               }
                               if (row->set == nullptr)
                                   return std::unexpected(option_stop{row->spelling, {}, false});
                               if (row->value.empty())
                                   return set(std::move(s), *row, {});
                               s.awaiting = &*row;
                               return s;
                           })
        .and_then([](state s) -> std::expected<parsed_options<T>, option_stop> {
            if (s.awaiting != nullptr)
                return std::unexpected(
                    option_stop{{}, std::format("{} requires an argument", s.awaiting->spelling), false});
            return std::move(s.parsed);
        });
}

/// The rows of @p table as the usage text shows them: two spaces, the
/// spelling and its value in a column, and the help, whose later lines are
/// set one space in from where its first begins.
template <class T>
std::string option_rows(std::span<const option<T>> table) {
    static constexpr std::size_t column = 24;
    // Folds, not a pipeline ending in ranges::to: Clang 23 rejects that over
    // libstdc++ 16's adaptors, and the style gates parse this header with it.
    const std::string indent = "\n" + std::string(2 + column + 2 + 1, ' ');
    const auto        set_in = [&](std::string_view help) {
        return std::ranges::fold_left(help, std::string(), [&](std::string out, char c) {
            return c == '\n' ? std::move(out) + indent : std::move(out) + c;
        });
    };
    return std::ranges::fold_left(table, std::string(), [&](std::string out, const option<T>& row) {
        const std::string name = std::string(row.spelling) +
                                 (row.alias.empty() ? std::string() : ", " + std::string(row.alias)) +
                                 (row.value.empty() ? std::string() : " " + std::string(row.value));
        return std::move(out) + std::format("  {:<{}}  {}\n", name, column, set_in(row.help));
    });
}

} // namespace beman::specgen::foundation

#endif // BEMAN_SPECGEN_FOUNDATION_OPTION_TABLE_HPP
