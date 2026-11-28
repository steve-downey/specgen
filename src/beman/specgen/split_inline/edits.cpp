// src/beman/specgen/split_inline/edits.cpp               -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/split_inline/edits.hpp>

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace beman::specgen::split_inline {

Applied apply_edits_tracked(std::string_view source, const std::vector<Edit>& edits) {
    struct State {
        Applied  applied;
        unsigned cursor = 0;
    };
    const auto apply = [&](State s, const Edit& e) {
        if (e.begin < s.cursor || e.end > source.size() || e.end < e.begin)
            return s; // overlapping or out of range: the planner never emits one
        s.applied.text += source.substr(s.cursor, e.begin - s.cursor);
        const auto at = static_cast<unsigned>(s.applied.text.size());
        s.applied.text += e.text;
        if (e.begin == e.end)
            s.applied.inserted.push_back({at, static_cast<unsigned>(s.applied.text.size())});
        s.cursor = e.end;
        return s;
    };
    State s = std::ranges::fold_left(edits, State{}, apply);
    s.applied.text += source.substr(s.cursor);
    return std::move(s.applied);
}

std::string apply_edits(std::string_view source, const std::vector<Edit>& edits) {
    return apply_edits_tracked(source, edits).text;
}

} // namespace beman::specgen::split_inline
