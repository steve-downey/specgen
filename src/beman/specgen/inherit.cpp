// src/beman/specgen/inherit.cpp                                   -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/inherit.hpp>

#include <beman/specgen/diagnostic.hpp>
#include <beman/specgen/diff.hpp>
#include <beman/specgen/diff/matching.hpp>
#include <beman/specgen/draft_import.hpp>
#include <beman/specgen/foundation/overloaded.hpp>
#include <beman/specgen/ir.hpp>
#include <beman/specgen/pairing.hpp>
#include <beman/specgen/synopsis_check.hpp>

#include <algorithm>
#include <cstddef>
#include <format>
#include <functional>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace beman::specgen::inherit {

namespace {

using foundation::overloaded;

std::string first_signature(const ir::SpecItem& item) {
    return item.decl.signatures.empty() ? std::string("a description with no declaration")
                                        : item.decl.signatures.front().text;
}

const ir::Section* find_section(const std::vector<ir::Node>& nodes, const std::string& stable_name) {
    const auto found = std::ranges::find_if(nodes, [&](const ir::Node& node) {
        const auto* section = std::get_if<ir::Section>(&node);
        return section != nullptr && section->stable_name == stable_name;
    });
    return found == nodes.end() ? nullptr : std::get_if<ir::Section>(&*found);
}

// How alike two declarations must read to pair: the differ's own threshold.
constexpr double kReadingThreshold = diff::Options{}.pairing_threshold;

// Which of its macro's two forms each span of `code` is written in, taken from
// the span of `from` that says the same thing: the same kind and payload, the
// first with the first. Only a span the document left to its context's default
// takes one, so a form set by hand stays.
void take_form(ir::CodeText& code, const ir::CodeText& from) {
    const diff::Matching matching =
        diff::best_first_matching(code.spans, from.spans, [](const ir::Span& span, const ir::Span& other) {
            return span.kind == other.kind && span.payload == other.payload ? std::optional(1.0) : std::nullopt;
        });
    // substrate generic algorithm: effect walk: each paired span takes its form from its pair.
    std::ranges::for_each(matching.pairs, [&](const std::pair<std::size_t, std::size_t>& pair) {
        ir::Span& span = code.spans[pair.first];
        if (!span.no_correction)
            span.no_correction = from.spans[pair.second].no_correction;
    });
}

// A declaration that pairs with a baseline declaration is typeset as the
// baseline's is (issue #330). The draft picks `\exposid` or `\exposidnc` by
// hand, and the importer keeps the choice; an extracted declaration has none,
// and took its context's default, so a paper's own wording differed from the
// draft's in a token the paper does not change. Each signature takes the forms
// of the baseline signature it reads most like. A baseline that was generated
// has no forms to give, and nothing moves.
void take_declaration_form(ir::SpecItem& item, const ir::SpecItem& from) {
    if (from.decl.signatures.empty())
        return;
    // substrate generic algorithm: effect walk: takes each signature's form from the nearest one in the baseline.
    std::ranges::for_each(item.decl.signatures, [&](ir::CodeText& code) {
        const auto alike = [&](const ir::CodeText& other) {
            return code == other ? 1.0
                                 : diff::declaration_similarity(draft_import::read_typed_listing(code),
                                                                draft_import::read_typed_listing(other));
        };
        take_form(code, *std::ranges::max_element(from.decl.signatures, std::ranges::less{}, alike));
    });
}

// The declarations of a synopsis, without the namespace it is enclosed in:
// `namespace std {` and its `}` are no part of what a declaration reads like.
ir::CodeText declarations_of(const ir::CodeText& code) {
    if (!code.text.starts_with("namespace "))
        return code;
    const std::size_t open  = code.text.find("{\n");
    const std::size_t close = code.text.rfind("\n}");
    if (open == std::string::npos || close == std::string::npos || close <= open + 2)
        return code;
    const std::size_t begin = open + 2;
    return ir::CodeText{code.text.substr(begin, close - begin),
                        code.spans | std::views::filter([&](const ir::Span& span) {
                            return span.begin >= begin && span.end <= close;
                        }) | std::views::transform([&](ir::Span span) {
                            span.begin -= begin;
                            span.end -= begin;
                            return span;
                        }) | std::ranges::to<std::vector>()};
}

// What the description beside `synopsis` inherits (issue #332): the
// description of the baseline declaration that reads most like the synopsis's.
// The draft writes such a declaration as an item, or as a declaration in a
// code block, and its description as the item's, or as the paragraphs after
// the declaration, up to the next node that declares something. Each baseline
// node it takes is claimed. Nothing reading alike is no description.
std::optional<ir::SpecItem> describe_by_declaration(const ir::Synopsis&          synopsis,
                                                    const std::vector<ir::Node>& baseline,
                                                    std::vector<bool>&           claimed) {
    const ir::CodeText ours  = draft_import::read_typed_listing(declarations_of(synopsis.code));
    const auto         score = [&](std::size_t i) -> double {
        if (claimed[i])
            return 0.0;
        if (const auto* item = std::get_if<ir::SpecItem>(&baseline[i]))
            return std::ranges::fold_left(item->decl.signatures, 0.0, [&](double best, const ir::CodeText& sig) {
                return std::max(best, diff::declaration_similarity(ours, draft_import::read_typed_listing(sig)));
            });
        if (const auto* other = std::get_if<ir::Synopsis>(&baseline[i]))
            return diff::declaration_similarity(ours, draft_import::read_typed_listing(declarations_of(other->code)));
        return 0.0;
    };
    const auto indices = std::views::iota(std::size_t{0}, baseline.size());
    const auto best    = std::ranges::max_element(indices, std::ranges::less{}, score);
    if (best == indices.end() || score(*best) < pairing::kReadingThreshold)
        return std::nullopt;
    claimed[*best] = true;
    if (const auto* item = std::get_if<ir::SpecItem>(&baseline[*best]);
        item != nullptr && ir::has_description(item->descr))
        return *item;
    // The nodes after the declaration, up to the first that declares something
    // or is claimed already, are its description.
    const auto describes = [](const auto& entry) {
        const auto& [node, taken] = entry;
        const auto* item          = std::get_if<ir::SpecItem>(&node);
        return !taken &&
               (std::holds_alternative<ir::FreeParagraph>(node) || (item != nullptr && item->decl.signatures.empty()));
    };
    ir::SpecItem from;
    // substrate generic algorithm: effect walk: gathers each describing node into the description and claims it.
    std::ranges::for_each(std::views::zip(baseline, claimed) | std::views::drop(*best + 1) |
                              std::views::take_while(describes),
                          [&](auto&& entry) {
                              auto&& [node, taken] = entry;
                              if (const auto* prose = std::get_if<ir::FreeParagraph>(&node)) {
                                  from.descr.leading.push_back(ir::BodyParagraph{prose->text});
                              } else {
                                  const auto& item = std::get<ir::SpecItem>(node);
                                  from.descr.leading.append_range(item.descr.leading);
                                  from.descr.elements.append_range(item.descr.elements);
                              }
                              taken = true;
                          });
    return from;
}

// The description `item` ends with, given the baseline's.
void inherit_description(ir::SpecItem& item, const ir::SpecItem& from, std::vector<Diagnostic>& out) {
    ir::ItemDescr resolved = from.descr;
    // substrate generic algorithm: effect walk: each of the item's own elements acts on the
    // baseline's element of its kind, which mutates the description built so far.
    for (ir::DescriptionElement& own : item.descr.elements) {
        const auto same_kind = std::ranges::find_if(
            resolved.elements, [&](const ir::DescriptionElement& e) { return e.kind == own.kind; });
        if (own.derived) {
            if (same_kind != resolved.elements.end()) {
                // The code's own derivation does not replace the draft's words;
                // it is what they are checked against.
                same_kind->conjuncts = std::move(own.conjuncts);
                same_kind->derived   = false;
            } else {
                resolved.elements.push_back(std::move(own));
            }
        } else if (same_kind != resolved.elements.end()) {
            *same_kind = std::move(own);
        } else {
            resolved.elements.push_back(std::move(own));
        }
    }
    if (!item.descr.leading.empty())
        resolved.leading = std::move(item.descr.leading);

    // substrate generic algorithm: scatter: each claim lands on the element it names.
    for (const ir::InheritedCover& cover : item.covers) {
        const auto target = std::ranges::find_if(
            resolved.elements, [&](const ir::DescriptionElement& e) { return e.kind == cover.kind; });
        if (target == resolved.elements.end())
            out.push_back({Severity::Error,
                           first_signature(item),
                           std::format("\\covers names the {} element, and neither the baseline's description nor "
                                       "this item has one",
                                       ir::element_name(cover.kind))});
        else
            target->coverage.push_back(cover.claim);
    }
    ir::canonicalize(resolved);
    item.descr    = std::move(resolved);
    item.as_draft = false;
    item.covers.clear();
}

// What cannot be patched is not reported here: `--validate` compares the
// result with the class's own declarations and says so once, with the same
// words it uses for an authored synopsis.
//
// A member the class has from a base class is not among its declarations. Its
// line takes its specifiers from the item that declares it, so the synopsis
// and that item, two declarations of one member, agree (issue #329).
void resolve_synopsis(ir::Synopsis& synopsis, const ir::Synopsis& from, const synopsis_check::Elsewhere& elsewhere) {
    synopsis.code =
        synopsis.declared ? synopsis_check::patch(from.code, *synopsis.declared, elsewhere).code : from.code;
    synopsis.as_draft = false;
}

// `enclosing` is the node lists from the document's own down to `current`,
// which is where a synopsis looks for the items that declare what its class
// does not.
// How many descriptions with no declaration `nodes` hold.
std::size_t bare_descriptions(const std::vector<ir::Node>& nodes) {
    return static_cast<std::size_t>(std::ranges::count_if(nodes, [](const ir::Node& node) {
        const auto* item = std::get_if<ir::SpecItem>(&node);
        return item != nullptr && item->bare_itemdescr;
    }));
}

// A subclause the document takes something of, and words fewer of whose
// descriptions with no declaration than the baseline's has: those past its
// last are in neither. One too many is the item's own finding.
void report_descriptions_left(const std::vector<ir::Node>& current,
                              const std::vector<ir::Node>& baseline,
                              const std::string&           where,
                              std::vector<Diagnostic>&     out) {
    const std::size_t theirs = bare_descriptions(baseline);
    const std::size_t ours   = bare_descriptions(current);
    if (ours >= theirs)
        return;
    const std::size_t left = theirs - ours;
    out.push_back({Severity::Warning,
                   std::format("section {}", where),
                   std::format("the baseline has {} {} with no declaration and the header {}; the last {} not "
                               "inherited",
                               theirs,
                               theirs == 1 ? "description" : "descriptions",
                               ours,
                               left == 1 ? std::string("one is") : std::format("{} are", left))});
}

void resolve_nodes(std::vector<ir::Node>&                     current,
                   const std::vector<ir::Node>&               baseline,
                   const std::string&                         where,
                   std::vector<const std::vector<ir::Node>*>& enclosing,
                   std::vector<Diagnostic>&                   out) {
    enclosing.push_back(&current);
    std::vector<bool> claimed(baseline.size(), false);
    // The items and synopses that ask to inherit, noted before the walk clears
    // the request.
    const std::vector<bool> asked =
        current | std::views::transform([](const ir::Node& node) {
            const auto* item     = std::get_if<ir::SpecItem>(&node);
            const auto* synopsis = std::get_if<ir::Synopsis>(&node);
            return (item != nullptr && item->as_draft) || (synopsis != nullptr && synopsis->as_draft);
        }) |
        std::ranges::to<std::vector>();
    if (!where.empty() && std::ranges::contains(asked, true))
        report_descriptions_left(current, baseline, where, out);
    // What asks to inherit pairs first, so that nothing else takes its pair; a
    // description beside a synopsis pairs by that synopsis's declaration in the
    // walk below instead. A description with no declaration pairs by its place
    // among those of its section, so every one of them takes part, the ones
    // the document words itself too: an `\asdraft` one after them takes the
    // baseline's of the same place.
    const std::vector<bool> pairs_now = std::views::zip(current, asked) | std::views::transform([](const auto& entry) {
                                            const auto& [node, ask] = entry;
                                            const auto* item        = std::get_if<ir::SpecItem>(&node);
                                            return (ask && (item == nullptr || !item->describes_synopsis)) ||
                                                   (item != nullptr && item->bare_itemdescr);
                                        }) |
                                        std::ranges::to<std::vector>();
    const std::vector<std::optional<std::size_t>> inherited = diff::pair_nodes(baseline, current, {}, pairs_now);
    const auto                                    claim     = [&](const std::optional<std::size_t>& pair) {
        if (pair)
            claimed[*pair] = true;
    };
    // substrate generic algorithm: effect walk: marks each paired baseline node claimed.
    std::ranges::for_each(inherited, claim);
    // The synopsis just before the node being resolved, which a description
    // beside it pairs by (`ir::SpecItem::describes_synopsis`).
    const ir::Synopsis* beside = nullptr;
    // substrate generic algorithm: effect walk: nodes of different kinds resolve differently, and a
    // description beside a synopsis claims baseline nodes as the walk reaches it.
    for (auto&& [node, pair] : std::views::zip(current, inherited)) {
        std::visit(
            overloaded{
                [&](ir::Section& section) {
                    const ir::Section* paired = find_section(baseline, section.stable_name);
                    if (paired != nullptr) {
                        resolve_nodes(section.children, paired->children, section.stable_name, enclosing, out);
                        return;
                    }
                    // A section the baseline lacks has nothing to inherit; an item in
                    // it that asks to is reported by the walk with an empty baseline.
                    resolve_nodes(section.children, {}, section.stable_name, enclosing, out);
                },
                [&](ir::SpecItem& item) {
                    if (!item.as_draft)
                        return;
                    if (item.describes_synopsis) {
                        const std::optional<ir::SpecItem> from =
                            beside == nullptr ? std::nullopt : describe_by_declaration(*beside, baseline, claimed);
                        if (!from || !ir::has_description(from->descr)) {
                            out.push_back({Severity::Error,
                                           beside == nullptr ? first_signature(item) : beside->name,
                                           std::format("\\asdraft: no declaration of the baseline{}{} that "
                                                       "reads like this one has a description",
                                                       where.empty() ? "" : "'s section ",
                                                       where)});
                            return;
                        }
                        inherit_description(item, *from, out);
                        item.describes_synopsis = false;
                        return;
                    }
                    const ir::SpecItem* from = pair ? std::get_if<ir::SpecItem>(&baseline[*pair]) : nullptr;
                    if (from == nullptr) {
                        out.push_back({Severity::Error,
                                       first_signature(item),
                                       std::format("\\asdraft: no item of the baseline{}{} declares this",
                                                   where.empty() ? "" : "'s section ",
                                                   where)});
                        return;
                    }
                    take_declaration_form(item, *from);
                    inherit_description(item, *from, out);
                },
                [&](ir::Synopsis& synopsis) {
                    if (!synopsis.as_draft)
                        return;
                    const ir::Synopsis* from = pair ? std::get_if<ir::Synopsis>(&baseline[*pair]) : nullptr;
                    if (from == nullptr) {
                        out.push_back({Severity::Error,
                                       synopsis.name + "/synopsis",
                                       std::format("\\asdraft-synopsis: no synopsis of `{}` in the baseline{}{}",
                                                   synopsis.name,
                                                   where.empty() ? "" : "'s section ",
                                                   where)});
                        return;
                    }
                    resolve_synopsis(synopsis, *from, synopsis_check::declared_elsewhere(enclosing));
                },
                [](ir::FreeParagraph&) {},
            },
            node);
        beside = std::get_if<ir::Synopsis>(&node);
    }
    // What is left of the baseline pairs with the items and synopses that
    // inherit nothing, for the typesetting of their declarations alone. After
    // the walk above, so that no `\asdraft` node loses its pair to one of
    // these. A synopsis takes the forms of its exposition-only names (issue
    // #341): the n-th span naming a member takes the form of the baseline's
    // n-th span naming it, which is the same member where the two list the
    // members in one order. An inherited synopsis is the baseline's already,
    // and an authored one keeps its escapes as typed.
    const std::vector<bool> typeset = std::views::zip(current, asked) | std::views::transform([](const auto& entry) {
                                          const auto& [node, ask] = entry;
                                          const auto* item        = std::get_if<ir::SpecItem>(&node);
                                          const auto* synopsis    = std::get_if<ir::Synopsis>(&node);
                                          return !ask && ((item != nullptr && !item->decl.signatures.empty()) ||
                                                          (synopsis != nullptr && !synopsis->code.spans.empty()));
                                      }) |
                                      std::ranges::to<std::vector>();
    const std::vector<std::optional<std::size_t>> formed = diff::pair_nodes(baseline, current, {}, typeset, claimed);
    // substrate generic algorithm: effect walk: each paired node takes its typesetting from its pair.
    std::ranges::for_each(std::views::zip(current, formed), [&](auto&& entry) {
        auto&& [node, pair] = entry;
        if (!pair)
            return;
        if (auto* item = std::get_if<ir::SpecItem>(&node))
            take_declaration_form(*item, std::get<ir::SpecItem>(baseline[*pair]));
        else if (auto* synopsis = std::get_if<ir::Synopsis>(&node))
            take_form(synopsis->code, std::get<ir::Synopsis>(baseline[*pair]).code);
    });
    enclosing.pop_back();
}

bool any_unresolved(const std::vector<ir::Node>& nodes) {
    return std::ranges::any_of(nodes, [](const ir::Node& node) {
        return std::visit(overloaded{
                              [](const ir::Section& section) { return any_unresolved(section.children); },
                              [](const ir::SpecItem& item) { return item.as_draft; },
                              [](const ir::Synopsis& synopsis) { return synopsis.as_draft; },
                              [](const ir::FreeParagraph&) { return false; },
                          },
                          node);
    });
}

} // namespace

bool has_unresolved(const ir::Document& document) { return any_unresolved(document.nodes); }

std::vector<Diagnostic> resolve(ir::Document& current, const ir::Document& baseline) {
    std::vector<Diagnostic>                   out;
    std::vector<const std::vector<ir::Node>*> enclosing;
    resolve_nodes(current.nodes, baseline.nodes, {}, enclosing, out);
    return out;
}

} // namespace beman::specgen::inherit
