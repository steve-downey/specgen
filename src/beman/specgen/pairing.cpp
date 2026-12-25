// src/beman/specgen/pairing.cpp                                      -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/pairing.hpp>

#include <beman/specgen/diff.hpp>
#include <beman/specgen/draft_import.hpp>
#include <beman/specgen/ir.hpp>

#include <algorithm>
#include <ranges>
#include <string>
#include <tuple>
#include <vector>

namespace beman::specgen::pairing {

std::vector<std::string> entity_names(const ir::SpecItem& item) {
    std::vector<std::string> names = item.decl.entities;
    std::ranges::sort(names);
    names.erase(std::ranges::unique(names).begin(), names.end());
    return names;
}

double declarations_alike(const ir::CodeText& a, const ir::CodeText& b) {
    if (a == b)
        return 1.0;
    const ir::CodeText x = draft_import::read_typed_listing(a);
    const ir::CodeText y = draft_import::read_typed_listing(b);
    return ir::without_typesetting(x) == ir::without_typesetting(y) ? 1.0 : diff::declaration_similarity(x, y);
}

double signatures_alike(const ir::SpecItem& a, const ir::SpecItem& b) {
    const auto scores = std::views::cartesian_product(a.decl.signatures, b.decl.signatures) |
                        std::views::transform(
                            [](const auto& pair) { return declarations_alike(std::get<0>(pair), std::get<1>(pair)); });
    return std::ranges::fold_left(scores, 0.0, [](double best, double score) { return std::max(best, score); });
}

} // namespace beman::specgen::pairing
