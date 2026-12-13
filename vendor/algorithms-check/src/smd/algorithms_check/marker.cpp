// src/smd/algorithms_check/marker.cpp                              -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <smd/algorithms_check/marker.hpp>

#include <clang/Basic/SourceLocation.h>
#include <clang/Basic/SourceManager.h>

#include <llvm/ADT/SmallVector.h>
#include <llvm/ADT/StringRef.h>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <format>
#include <iterator>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <vector>

bool smd::algorithms_check::is_comment_line(llvm::StringRef line) {
    const llvm::StringRef trimmed = line.ltrim(" \t");
    return trimmed.starts_with("//") || trimmed.starts_with("/*") || trimmed.starts_with("*");
}

std::optional<llvm::StringRef> smd::algorithms_check::marker_line(const clang::SourceManager& sm,
                                                                  clang::SourceLocation       site,
                                                                  llvm::StringRef             marker) {
    const auto [file, offset]    = sm.getDecomposedLoc(site);
    bool                  broken = false;
    const llvm::StringRef buffer = sm.getBufferData(file, &broken);
    if (broken)
        return llvm::StringRef();

    // The site's own line first: the trailing-comment form.
    // (llvm::StringRef::rfind searches [0, From), so npos + 1 lands on
    // offset 0 for a site on the buffer's first line.)
    const std::size_t line_begin = buffer.rfind('\n', offset) + 1;
    std::size_t       line_end   = buffer.find('\n', offset);
    if (line_end == llvm::StringRef::npos)
        line_end = buffer.size();
    if (const llvm::StringRef own = buffer.slice(line_begin, line_end); own.contains(marker))
        return own;

    // Then the contiguous comment block directly above: walk upward
    // while each line is a comment line, stopping at the first that is
    // not -- a marker separated from its site by code marks nothing.
    // substrate generic algorithm: cursor scan: an upward unfold over the buffer's
    // line structure with two early exits; there is no range of lines to
    // fold until this loop manufactures it.
    for (std::size_t begin = line_begin; begin > 0;) {
        const std::size_t     prev_begin = buffer.rfind('\n', begin - 1) + 1;
        const llvm::StringRef prev       = buffer.slice(prev_begin, begin - 1);
        if (!is_comment_line(prev))
            break;
        if (prev.contains(marker))
            return prev;
        begin = prev_begin;
    }
    return std::nullopt;
}

bool smd::algorithms_check::reason_has_kind(llvm::StringRef                          line,
                                            llvm::StringRef                          marker,
                                            const llvm::SmallVector<std::string, 8>& kinds,
                                            llvm::StringRef                          implements_kind) {
    if (line.empty() || kinds.empty())
        return true;
    llvm::StringRef reason = line.substr(line.find(marker) + marker.size());
    if (!reason.consume_front(": "))
        return false;
    return std::ranges::any_of(kinds, [&](llvm::StringRef kind) {
        if (!reason.starts_with(kind))
            return false;
        const llvm::StringRef rest = reason.substr(kind.size());
        if (kind == implements_kind)
            return rest.size() > 1 && rest.front() == ' ' && std::isalnum(static_cast<unsigned char>(rest[1])) != 0;
        return rest.empty() || std::isalnum(static_cast<unsigned char>(rest.front())) == 0;
    });
}

llvm::SmallVector<std::string, 8> smd::algorithms_check::split_list(llvm::StringRef value) {
    llvm::SmallVector<llvm::StringRef, 8> parts;
    value.split(parts, ';', -1, false);
    llvm::SmallVector<std::string, 8> entries;
    std::ranges::copy(parts | std::views::transform([](llvm::StringRef part) { return part.trim(); }) |
                          std::views::filter([](llvm::StringRef part) { return !part.empty(); }) |
                          std::views::transform([](llvm::StringRef part) { return part.str(); }),
                      std::back_inserter(entries));
    return entries;
}

std::string smd::algorithms_check::spelled_kinds(const llvm::SmallVector<std::string, 8>& kinds,
                                                 llvm::StringRef                          implements_kind) {
    const auto quoted = std::ranges::to<std::vector<std::string>>(
        kinds | std::views::transform([&](const std::string& kind) {
            return kind == implements_kind ? std::format("'{} <name>'", kind) : std::format("'{}'", kind);
        }));
    if (quoted.size() < 2)
        return quoted.empty() ? std::string() : quoted.front();
    const auto head = std::ranges::to<std::string>(quoted | std::views::take(quoted.size() - 1) |
                                                   std::views::join_with(std::string_view(", ")));
    return std::format("{} or {}", head, quoted.back());
}
