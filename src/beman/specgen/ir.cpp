// src/beman/specgen/ir.cpp                                         -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/ir.hpp>
#include <beman/specgen/foundation/overloaded.hpp>
#include <ranges>
#include <variant>
#include <vector>

#include <beman/specgen/foundation/enumeration.hpp>
#include <beman/specgen/parse/parser.hpp>

#include <algorithm>
#include <cctype>
#include <concepts>
#include <cstddef>
#include <format>
#include <array>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include <beman/specgen/foundation/overloaded.hpp>

namespace beman::specgen::ir {

std::optional<FootnotePiece> footnote_piece(const Inline& piece) {
    return std::visit(
        [](const auto& v) -> std::optional<FootnotePiece> {
            // type dispatch: a trait sorts every alternative into a footnote piece or not, and the else branch
            // takes the rest, so no alternative can be missed.
            if constexpr (std::is_constructible_v<FootnotePiece, decltype(v)>)
                return FootnotePiece{v};
            else
                return std::nullopt;
        },
        piece);
}

namespace {

using namespace std::string_view_literals;

// One total table per enumeration: an enumerator missing from it fails to
// compile (foundation/enumeration.hpp), where a hand-sized array or a switch
// with a fallback would answer "?" in its place. The names are part of the
// JSON schema a hand-written validate-mode golden spells out, so the reverse
// lookup reads the same table, and one table cannot drift from itself.
inline constexpr auto kElementNames =
    foundation::table<ElementKind>(foundation::is<ElementKind::Constraints>("constraints"sv),
                                   foundation::is<ElementKind::Mandates>("mandates"sv),
                                   foundation::is<ElementKind::ConstantWhen>("constantwhen"sv),
                                   foundation::is<ElementKind::Expects>("expects"sv),
                                   foundation::is<ElementKind::HardExpects>("hardexpects"sv),
                                   foundation::is<ElementKind::Effects>("effects"sv),
                                   foundation::is<ElementKind::Sync>("sync"sv),
                                   foundation::is<ElementKind::Ensures>("ensures"sv),
                                   foundation::is<ElementKind::Result>("result"sv),
                                   foundation::is<ElementKind::Returns>("returns"sv),
                                   foundation::is<ElementKind::Throws>("throws"sv),
                                   foundation::is<ElementKind::Complexity>("complexity"sv),
                                   foundation::is<ElementKind::Remarks>("remarks"sv),
                                   foundation::is<ElementKind::Errors>("errors"sv),
                                   foundation::is<ElementKind::Recommended>("recommended"sv),
                                   foundation::is<ElementKind::Type>("ctype"sv),
                                   foundation::is<ElementKind::TemplAlias>("templalias"sv),
                                   foundation::is<ElementKind::ImplLimits>("implimits"sv),
                                   foundation::is<ElementKind::Required>("required"sv),
                                   foundation::is<ElementKind::ReturnType>("returntype"sv),
                                   foundation::is<ElementKind::Default>("default"sv));

inline constexpr auto kDispositionNames =
    foundation::table<Disposition>(foundation::is<Disposition::Described>("described"sv),
                                   foundation::is<Disposition::Routed>("routed"sv),
                                   foundation::is<Disposition::Merged>("merged"sv),
                                   foundation::is<Disposition::Omitted>("omitted"sv),
                                   foundation::is<Disposition::Defaulted>("defaulted"sv),
                                   foundation::is<Disposition::Declared>("declared"sv),
                                   foundation::is<Disposition::Expos>("expos"sv),
                                   foundation::is<Disposition::Private>("private"sv),
                                   foundation::is<Disposition::Undocumented>("undocumented"sv));

inline constexpr auto kMemberKindNames =
    foundation::table<MemberKind>(foundation::is<MemberKind::Function>("function"sv),
                                  foundation::is<MemberKind::Data>("data"sv),
                                  foundation::is<MemberKind::Alias>("alias"sv));

inline constexpr auto kSpanKindNames =
    foundation::table<SpanKind>(foundation::is<SpanKind::ExposId>("exposid"sv),
                                foundation::is<SpanKind::SeeBelow>("seebelow"sv),
                                foundation::is<SpanKind::ImplDefined>("impl-defined"sv),
                                foundation::is<SpanKind::Placeholder>("placeholder"sv),
                                foundation::is<SpanKind::Ref>("ref"sv),
                                foundation::is<SpanKind::LibraryIndex>("library-index"sv),
                                foundation::is<SpanKind::CvQualifier>("cvqual"sv),
                                foundation::is<SpanKind::Optional>("opt"sv),
                                foundation::is<SpanKind::MathVariable>("math-variable"sv),
                                foundation::is<SpanKind::Subscript>("subscript"sv),
                                foundation::is<SpanKind::CodeSubscript>("code-subscript"sv),
                                foundation::is<SpanKind::Math>("math"sv),
                                foundation::is<SpanKind::Ordinal>("ordinal"sv),
                                foundation::is<SpanKind::ConceptName>("concept"sv),
                                foundation::is<SpanKind::ConceptDefinition>("concept-definition"sv),
                                foundation::is<SpanKind::Macro>("macro"sv),
                                foundation::is<SpanKind::Keyword>("keyword"sv),
                                foundation::is<SpanKind::ExposConcept>("expos-concept"sv),
                                foundation::is<SpanKind::Ellipsis>("ellipsis"sv),
                                foundation::is<SpanKind::Mname>("mname"sv),
                                foundation::is<SpanKind::Verbatim>("verbatim"sv),
                                foundation::is<SpanKind::Italic>("italic"sv),
                                foundation::is<SpanKind::Caret>("caret"sv),
                                foundation::is<SpanKind::Reflexpr>("reflexpr"sv));

inline constexpr auto kLayoutHintNames =
    foundation::table<LayoutHintKind>(foundation::is<LayoutHintKind::Break>("brk"sv),
                                      foundation::is<LayoutHintKind::Hyphen>("hyphen"sv),
                                      foundation::is<LayoutHintKind::LineBreak>("linebreak"sv),
                                      foundation::is<LayoutHintKind::NewLine>("newline"sv),
                                      foundation::is<LayoutHintKind::Tie>("tie"sv),
                                      foundation::is<LayoutHintKind::CellBreak>("br"sv),
                                      foundation::is<LayoutHintKind::MathOpen>("math-open"sv),
                                      foundation::is<LayoutHintKind::ForcedBreak>("forced-break"sv),
                                      foundation::is<LayoutHintKind::Reflexpr>("reflexpr"sv),
                                      foundation::is<LayoutHintKind::ReflexprEnd>("reflexpr-end"sv));
inline constexpr auto kTableRuleNames = foundation::table<TableRule>(foundation::is<TableRule::None>("none"sv),
                                                                     foundation::is<TableRule::TopLine>("topline"sv),
                                                                     foundation::is<TableRule::RowSep>("rowsep"sv),
                                                                     foundation::is<TableRule::CapSep>("capsep"sv),
                                                                     foundation::is<TableRule::HLine>("hline"sv));

inline constexpr auto kTermRoleNames =
    foundation::table<TermRole>(foundation::is<TermRole::Term>("term"sv),
                                foundation::is<TermRole::Definition>("definition"sv),
                                foundation::is<TermRole::ElementName>("element-name"sv),
                                foundation::is<TermRole::Grammar>("grammar"sv),
                                foundation::is<TermRole::FormatGrammar>("format-grammar"sv),
                                foundation::is<TermRole::AdjectiveDefinition>("adjective-definition"sv),
                                foundation::is<TermRole::Italic>("italic"sv),
                                foundation::is<TermRole::Bold>("bold"sv),
                                foundation::is<TermRole::Box>("box"sv),
                                foundation::is<TermRole::RegexGrammar>("regex-grammar"sv),
                                foundation::is<TermRole::LocaleGrammar>("locale-grammar"sv));

inline constexpr auto kTermMacros =
    foundation::table<TermRole>(foundation::is<TermRole::Term>("term"sv),
                                foundation::is<TermRole::Definition>("defn"sv),
                                foundation::is<TermRole::ElementName>("Fundescx"sv),
                                foundation::is<TermRole::Grammar>("grammarterm"sv),
                                foundation::is<TermRole::FormatGrammar>("fmtgrammarterm"sv),
                                foundation::is<TermRole::AdjectiveDefinition>("defnadj"sv),
                                foundation::is<TermRole::Italic>("textit"sv),
                                foundation::is<TermRole::Bold>("textbf"sv),
                                foundation::is<TermRole::Box>("mbox"sv),
                                foundation::is<TermRole::RegexGrammar>("regrammarterm"sv),
                                foundation::is<TermRole::LocaleGrammar>("locgrammarterm"sv));

inline constexpr auto kOldConceptFormNames =
    foundation::table<OldConceptForm>(foundation::is<OldConceptForm::Use>("use"sv),
                                      foundation::is<OldConceptForm::Definition>("definition"sv),
                                      foundation::is<OldConceptForm::Name>("name"sv),
                                      foundation::is<OldConceptForm::New>("new"sv),
                                      foundation::is<OldConceptForm::NewDefinition>("new-definition"sv));

inline constexpr auto kOldConceptMacros =
    foundation::table<OldConceptForm>(foundation::is<OldConceptForm::Use>("oldconcept"sv),
                                      foundation::is<OldConceptForm::Definition>("defnoldconcept"sv),
                                      foundation::is<OldConceptForm::Name>("oldconceptname"sv),
                                      foundation::is<OldConceptForm::New>("newoldconcept"sv),
                                      foundation::is<OldConceptForm::NewDefinition>("defnnewoldconcept"sv));

inline constexpr auto kPhraseNames =
    foundation::table<Phrase>(foundation::is<Phrase::ImplementationDefined>("implementation-defined"sv),
                              foundation::is<Phrase::Ntbs>("ntbs"sv),
                              foundation::is<Phrase::Ntmbs>("ntmbs"sv),
                              foundation::is<Phrase::Cpp>("cpp"sv),
                              foundation::is<Phrase::IsoC>("iso-c"sv),
                              foundation::is<Phrase::Citation>("citation"sv),
                              foundation::is<Phrase::CodePoint>("code-point"sv),
                              foundation::is<Phrase::UnicodeName>("unicode-name"sv),
                              foundation::is<Phrase::Unicode>("unicode"sv),
                              foundation::is<Phrase::LogicalOperator>("logical-operator"sv),
                              foundation::is<Phrase::Ellipsis>("ellipsis"sv),
                              foundation::is<Phrase::IsoFloat>("iso-float"sv),
                              foundation::is<Phrase::Registered>("registered"sv),
                              foundation::is<Phrase::State>("state"sv));

inline constexpr auto kPhraseWords =
    foundation::table<Phrase>(foundation::is<Phrase::ImplementationDefined>("implementation-defined"sv),
                              foundation::is<Phrase::Ntbs>("NTBS"sv),
                              foundation::is<Phrase::Ntmbs>("NTMBS"sv),
                              foundation::is<Phrase::Cpp>("C++"sv),
                              foundation::is<Phrase::IsoC>("See also: ISO C, "sv),
                              foundation::is<Phrase::Citation>("["sv),
                              foundation::is<Phrase::CodePoint>("U+"sv),
                              foundation::is<Phrase::UnicodeName>(""sv),
                              foundation::is<Phrase::Unicode>(""sv),
                              foundation::is<Phrase::LogicalOperator>(""sv),
                              foundation::is<Phrase::Ellipsis>("..."sv),
                              foundation::is<Phrase::IsoFloat>("ISO/IEC 60559"sv),
                              foundation::is<Phrase::Registered>("®"sv),
                              foundation::is<Phrase::State>(""sv));

inline constexpr auto kPhraseMacros =
    foundation::table<Phrase>(foundation::is<Phrase::ImplementationDefined>("impldef"sv),
                              foundation::is<Phrase::Ntbs>("ntbs"sv),
                              foundation::is<Phrase::Ntmbs>("ntmbs"sv),
                              foundation::is<Phrase::Cpp>("Cpp"sv),
                              foundation::is<Phrase::IsoC>("xrefc"sv),
                              foundation::is<Phrase::Citation>("supercite"sv),
                              foundation::is<Phrase::CodePoint>("ucode"sv),
                              foundation::is<Phrase::UnicodeName>("uname"sv),
                              foundation::is<Phrase::Unicode>("unicode"sv),
                              foundation::is<Phrase::LogicalOperator>("logop"sv),
                              foundation::is<Phrase::Ellipsis>("ldots"sv),
                              foundation::is<Phrase::IsoFloat>("IsoFloatUndated"sv),
                              foundation::is<Phrase::Registered>("textregistered"sv),
                              foundation::is<Phrase::State>("state"sv));

inline constexpr auto kRangeKindNames =
    foundation::table<RangeKind>(foundation::is<RangeKind::HalfOpen>("half-open"sv),
                                 foundation::is<RangeKind::Closed>("closed"sv),
                                 foundation::is<RangeKind::OpenClosed>("open-closed"sv),
                                 foundation::is<RangeKind::Open>("open"sv),
                                 foundation::is<RangeKind::Counted>("counted"sv));

inline constexpr auto kRangeMacros =
    foundation::table<RangeKind>(foundation::is<RangeKind::HalfOpen>("range"sv),
                                 foundation::is<RangeKind::Closed>("crange"sv),
                                 foundation::is<RangeKind::OpenClosed>("brange"sv),
                                 foundation::is<RangeKind::Open>("orange"sv),
                                 foundation::is<RangeKind::Counted>("countedrange"sv));

inline constexpr auto kHeaderRoleNames =
    foundation::table<HeaderRole>(foundation::is<HeaderRole::Named>("named"sv),
                                  foundation::is<HeaderRole::Defined>("defined"sv),
                                  foundation::is<HeaderRole::Absent>("absent"sv));

// The macro of each role that takes the name alone and refers to nothing.
inline constexpr auto kHeaderMacros =
    foundation::table<HeaderRole>(foundation::is<HeaderRole::Named>("libheader"sv),
                                  foundation::is<HeaderRole::Defined>("libheaderdef"sv),
                                  foundation::is<HeaderRole::Absent>("libnoheader"sv));

inline constexpr auto kRangeFrames =
    foundation::table<RangeKind>(foundation::is<RangeKind::HalfOpen>(RangeFrame{"["sv, ", "sv, ")"sv}),
                                 foundation::is<RangeKind::Closed>(RangeFrame{"["sv, ", "sv, "]"sv}),
                                 foundation::is<RangeKind::OpenClosed>(RangeFrame{"("sv, ", "sv, "]"sv}),
                                 foundation::is<RangeKind::Open>(RangeFrame{"("sv, ", "sv, ")"sv}),
                                 foundation::is<RangeKind::Counted>(RangeFrame{""sv, " + [0, "sv, ")"sv}));

inline constexpr auto kChangeNames = foundation::table<Change>(foundation::is<Change::Same>("same"sv),
                                                               foundation::is<Change::Added>("added"sv),
                                                               foundation::is<Change::Removed>("removed"sv),
                                                               foundation::is<Change::Elided>("elided"sv));

inline constexpr auto kIndexKindNames =
    foundation::table<IndexKind>(foundation::is<IndexKind::Global>("global"sv),
                                 foundation::is<IndexKind::Constructor>("ctor"sv),
                                 foundation::is<IndexKind::Destructor>("dtor"sv),
                                 foundation::is<IndexKind::Member>("member"sv),
                                 foundation::is<IndexKind::MemberX>("memberx"sv),
                                 foundation::is<IndexKind::MemberExpos>("memberexpos"sv),
                                 foundation::is<IndexKind::Zombie>("zombie"sv),
                                 foundation::is<IndexKind::Misc>("misc"sv));

template <class E>
std::optional<E> enumerator_named(const foundation::total_table<E, std::string_view>& names, std::string_view name) {
    const auto found = std::ranges::find_if(foundation::enumerators<E>, [&](E e) { return names[e] == name; });
    return found != foundation::enumerators<E>.end() ? std::optional<E>{*found} : std::nullopt;
}

} // namespace

std::string_view        span_kind_name(SpanKind k) { return kSpanKindNames[k]; }
std::optional<SpanKind> span_kind_from_name(std::string_view s) { return enumerator_named(kSpanKindNames, s); }

std::string_view         index_kind_name(IndexKind k) { return kIndexKindNames[k]; }
std::optional<IndexKind> index_kind_from_name(std::string_view s) { return enumerator_named(kIndexKindNames, s); }

std::string_view           element_name(ElementKind k) { return kElementNames[k]; }
std::optional<ElementKind> element_from_name(std::string_view s) { return enumerator_named(kElementNames, s); }

std::string_view           disposition_name(Disposition d) { return kDispositionNames[d]; }
std::optional<Disposition> disposition_from_name(std::string_view s) { return enumerator_named(kDispositionNames, s); }

std::string_view          member_kind_name(MemberKind k) { return kMemberKindNames[k]; }
std::optional<MemberKind> member_kind_from_name(std::string_view s) { return enumerator_named(kMemberKindNames, s); }

std::string_view              layout_hint_name(LayoutHintKind k) { return kLayoutHintNames[k]; }
std::optional<LayoutHintKind> layout_hint_from_name(std::string_view s) {
    return enumerator_named(kLayoutHintNames, s);
}

std::string_view         table_rule_name(TableRule r) { return kTableRuleNames[r]; }
std::optional<TableRule> table_rule_from_name(std::string_view s) { return enumerator_named(kTableRuleNames, s); }

std::string_view        term_role_name(TermRole r) { return kTermRoleNames[r]; }
std::optional<TermRole> term_role_from_name(std::string_view s) { return enumerator_named(kTermRoleNames, s); }
std::string_view        term_macro(TermRole r) { return kTermMacros[r]; }
std::optional<TermRole> term_from_macro(std::string_view s) {
    if (s == "defnx")
        return TermRole::Definition;
    return s == "defnadjx" ? std::optional{TermRole::AdjectiveDefinition} : enumerator_named(kTermMacros, s);
}

TermInline adjective_definition(TextInline adjective, std::vector<TermPiece> noun) {
    TermInline term{
        .content = {}, .role = TermRole::AdjectiveDefinition, .index = {}, .adjective = adjective.text.size()};
    adjective.text += ' ';
    // A noun that opens with text continues the adjective's piece.
    auto rest = std::ranges::subrange(noun);
    if (!noun.empty() && std::holds_alternative<TextInline>(noun.front())) {
        append_text(adjective, std::get<TextInline>(noun.front()));
        rest.advance(1);
    }
    term.content.emplace_back(std::move(adjective));
    term.content.append_range(rest);
    return term;
}

std::optional<AdjectiveParts> adjective_parts(const TermInline& term) {
    if (term.role != TermRole::AdjectiveDefinition || term.content.empty() || term.adjective == 0)
        return std::nullopt;
    const auto* first = std::get_if<TextInline>(&term.content.front());
    if (first == nullptr || term.adjective >= first->text.size() || first->text[term.adjective] != ' ')
        return std::nullopt;
    AdjectiveParts parts{text_piece(*first, 0, term.adjective), {}};
    if (term.adjective + 1 < first->text.size())
        parts.noun.emplace_back(text_piece(*first, term.adjective + 1, first->text.size()));
    parts.noun.append_range(term.content | std::views::drop(1));
    return parts;
}

std::string_view              old_concept_form_name(OldConceptForm f) { return kOldConceptFormNames[f]; }
std::optional<OldConceptForm> old_concept_form_from_name(std::string_view s) {
    return enumerator_named(kOldConceptFormNames, s);
}
std::string_view              old_concept_macro(OldConceptForm f) { return kOldConceptMacros[f]; }
std::optional<OldConceptForm> old_concept_from_macro(std::string_view s) {
    return enumerator_named(kOldConceptMacros, s);
}
std::string old_concept_text(const OldConceptRef& v) {
    const bool added = v.form == OldConceptForm::New || v.form == OldConceptForm::NewDefinition;
    return added ? v.name : "Cpp17" + v.name;
}
bool old_concept_is_italic(const OldConceptRef& v) { return v.form != OldConceptForm::Name; }

std::string_view      phrase_name(Phrase p) { return kPhraseNames[p]; }
std::optional<Phrase> phrase_from_name(std::string_view s) { return enumerator_named(kPhraseNames, s); }
std::string_view      phrase_words(Phrase p) { return kPhraseWords[p]; }
std::string_view      phrase_macro(Phrase p) { return kPhraseMacros[p]; }
std::optional<Phrase> phrase_from_macro(std::string_view s) { return enumerator_named(kPhraseMacros, s); }
bool                  phrase_prints_argument(Phrase p) {
    constexpr Phrase printing[]{
        Phrase::IsoC,
        Phrase::Citation,
        Phrase::CodePoint,
        Phrase::UnicodeName,
        Phrase::Unicode,
        Phrase::LogicalOperator,
        Phrase::State,
    };
    return std::ranges::contains(printing, p);
}
std::string phrase_text(const PhraseInline& v) {
    // What the draft sets in small capitals, in capitals.
    const auto upper = [](std::string_view text) {
        return text | std::views::transform([](char c) {
                   return static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
               }) |
               std::ranges::to<std::string>();
    };
    const auto words = [&] { return std::string(phrase_words(v.phrase)); };
    return foundation::match(
        v.phrase,
        foundation::when<Phrase::ImplementationDefined>([&] { return words(); }),
        foundation::when<Phrase::Ntbs>([&] { return words(); }),
        foundation::when<Phrase::Ntmbs>([&] { return words(); }),
        foundation::when<Phrase::Cpp>([&] { return words(); }),
        foundation::when<Phrase::IsoC>([&] { return words() + v.index; }),
        foundation::when<Phrase::Citation>([&] { return words() + v.index + ']'; }),
        foundation::when<Phrase::CodePoint>([&] { return words() + upper(v.index); }),
        foundation::when<Phrase::UnicodeName>([&] { return upper(v.index); }),
        foundation::when<Phrase::Unicode>([&] { return "U+" + upper(v.index) + ' ' + upper(v.name); }),
        foundation::when<Phrase::LogicalOperator>([&] { return upper(v.index); }),
        foundation::when<Phrase::Ellipsis>([&] { return words(); }),
        foundation::when<Phrase::IsoFloat>([&] { return words(); }),
        foundation::when<Phrase::Registered>([&] { return words(); }),
        foundation::when<Phrase::State>([&] { return v.index + '_' + v.name; }));
}

std::optional<SmallCapitals> small_capitals(const PhraseInline& phrase) {
    const auto lower = [](std::string_view text) {
        return text | std::views::transform([](char c) {
                   return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
               }) |
               std::ranges::to<std::string>();
    };
    // `\ntbs` and `\ntmbs`, the draft's `\NTS`.
    if (phrase.phrase == Phrase::Ntbs || phrase.phrase == Phrase::Ntmbs)
        return SmallCapitals{"", std::string(phrase_macro(phrase.phrase))};
    if (phrase.phrase == Phrase::UnicodeName || phrase.phrase == Phrase::LogicalOperator)
        return SmallCapitals{"", lower(phrase.index)};
    if (phrase.phrase == Phrase::Unicode)
        return SmallCapitals{phrase_text(PhraseInline{Phrase::CodePoint, phrase.index}) + ' ', lower(phrase.name)};
    return std::nullopt;
}

std::string_view         range_kind_name(RangeKind k) { return kRangeKindNames[k]; }
std::optional<RangeKind> range_kind_from_name(std::string_view s) { return enumerator_named(kRangeKindNames, s); }
std::string_view         range_macro(RangeKind k) { return kRangeMacros[k]; }
std::optional<RangeKind> range_from_macro(std::string_view s) { return enumerator_named(kRangeMacros, s); }
RangeFrame               range_frame(RangeKind k) { return kRangeFrames[k]; }

std::string_view          header_role_name(HeaderRole r) { return kHeaderRoleNames[r]; }
std::optional<HeaderRole> header_role_from_name(std::string_view s) { return enumerator_named(kHeaderRoleNames, s); }

namespace {
// The subclause `\libheaderref{name}` and `\libdeprheaderref{name}` refer to.
std::string synopsis_of(std::string_view name) { return std::string(name) + ".syn"; }
std::string deprecated_synopsis_of(std::string_view name) { return "depr." + synopsis_of(name); }
} // namespace

bool is_header_macro(std::string_view macro) {
    return enumerator_named(kHeaderMacros, macro).has_value() || macro == "libheaderref" ||
           macro == "libdeprheaderref" || macro == "libheaderrefx";
}

std::optional<HeaderInline>
header_from_macro(std::string_view macro, std::string_view name, const std::string_view* second) {
    if (const auto role = enumerator_named(kHeaderMacros, macro))
        return HeaderInline{std::string(name), *role, {}};
    if (macro == "libheaderref")
        return HeaderInline{std::string(name), HeaderRole::Named, synopsis_of(name)};
    if (macro == "libdeprheaderref")
        return HeaderInline{std::string(name), HeaderRole::Named, deprecated_synopsis_of(name)};
    if (macro == "libheaderrefx" && second != nullptr)
        return HeaderInline{std::string(name), HeaderRole::Named, std::string(*second)};
    return std::nullopt;
}

CodeText header_code(const HeaderInline& v) { return CodeText{'<' + v.name + '>', {}}; }

std::string header_macro_text(const HeaderInline& v) {
    if (v.role != HeaderRole::Named || v.ref.empty())
        return "\\" + std::string(kHeaderMacros[v.role]) + '{' + v.name + '}';
    if (v.ref == synopsis_of(v.name))
        return "\\libheaderref{" + v.name + '}';
    if (v.ref == deprecated_synopsis_of(v.name))
        return "\\libdeprheaderref{" + v.name + '}';
    return "\\libheaderrefx{" + v.name + "}{" + v.ref + '}';
}

namespace {

// `more` joined onto the end of `code`, its spans, marks and hints moved along.
void append_code(CodeText& code, const CodeText& more) {
    const std::size_t shift = code.text.size();
    code.spans.append_range(more.spans | std::views::transform([&](Span span) {
                                span.begin += shift;
                                span.end += shift;
                                return span;
                            }));
    code.changes.append_range(more.changes | std::views::transform([&](ChangeRun run) {
                                  run.begin += shift;
                                  run.end += shift;
                                  return run;
                              }));
    code.hints.append_range(more.hints | std::views::transform([&](LayoutHint hint) {
                                hint.at += shift;
                                return hint;
                            }));
    code.text += more.text;
}

} // namespace

namespace {

// The control words of mathematics that LaTeX, pandoc and MathJax all set.
// Sorted, for the binary search.
constexpr std::string_view kStandardMath[]{
    "Delta",    "Gamma",   "Lambda",       "Omega",      "Phi",       "Pi",         "Psi",    "Sigma",   "Theta",
    "Upsilon",  "Xi",      "alpha",        "approx",     "backslash", "beta",       "bigl",   "bigr",    "bmod",
    "bot",      "cap",     "cdot",         "cdots",      "chi",       "cup",        "delta",  "dotsb",   "dotsc",
    "ell",      "epsilon", "equiv",        "eta",        "exp",       "frac",       "gamma",  "ge",      "geq",
    "in",       "infty",   "iota",         "kappa",      "lambda",    "land",       "lceil",  "ldots",   "le",
    "left",     "leq",     "lfloor",       "ln",         "lnot",      "log",        "lor",    "mathcal", "mathit",
    "mathrm",   "mathsf",  "mathtt",       "max",        "min",       "mod",        "mu",     "ne",      "neq",
    "nu",       "omega",   "operatorname", "phi",        "pi",        "pm",         "prod",   "psi",     "qquad",
    "quad",     "rceil",   "rfloor",       "rho",        "right",     "rightarrow", "sigma",  "sqrt",    "subset",
    "subseteq", "sum",     "tau",          "text",       "textit",    "textrm",     "texttt", "theta",   "times",
    "to",       "top",     "upsilon",      "varepsilon", "varphi",    "xi",         "zeta"};
static_assert(std::ranges::is_sorted(kStandardMath));

// The draft's own macros a formula may hold, and what each is outside the
// draft's LaTeX: the opening of a group the macro's argument fills, and what
// follows the group.
struct MathRewrite {
    std::string_view macro;
    std::string_view opening;
    std::string_view closing;
};
constexpr MathRewrite kMathRewrites[]{{"tcode", "\\mathtt{", "}"},
                                      {"exposid", "\\mathit{", "}"},
                                      {"placeholder", "\\mathit{", "}"},
                                      {"bigoh", "\\mathcal{O}(", ")"}};

const MathRewrite* math_rewrite_of(std::string_view word) {
    const auto it = std::ranges::find(kMathRewrites, word, &MathRewrite::macro);
    return it == std::end(kMathRewrites) ? nullptr : &*it;
}

bool is_math_letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

// The control word at `at`, a backslash: its letters, or nothing for a
// control symbol (`\,`, `\{`), which every reader of mathematics sets.
std::string_view math_word_at(std::string_view tex, std::size_t at) {
    const std::string_view rest = tex.substr(at + 1);
    return rest.substr(0, static_cast<std::size_t>(std::ranges::find_if_not(rest, is_math_letter) - rest.begin()));
}

} // namespace

std::optional<std::string> unportable_math_macro(std::string_view tex) {
    // What follows each backslash opens with its control word; a control
    // symbol has none.
    auto       words = tex | std::views::split('\\') | std::views::drop(1) | std::views::transform([](auto&& chunk) {
                     const std::string_view rest(chunk.begin(), chunk.end());
                     return rest.substr(
                         0, static_cast<std::size_t>(std::ranges::find_if_not(rest, is_math_letter) - rest.begin()));
                       });
    const auto found = std::ranges::find_if(words, [](std::string_view word) {
        return !word.empty() && !std::ranges::binary_search(kStandardMath, word) && math_rewrite_of(word) == nullptr;
    });
    if (found == words.end())
        return std::nullopt;
    return '\\' + std::string(*found);
}

std::string portable_math(std::string_view tex) {
    // The first of the draft's macros with its argument, if any.
    const auto offsets = std::views::iota(std::size_t{0}, tex.size());
    const auto at      = std::ranges::find_if(offsets, [&](std::size_t i) {
        if (tex[i] != '\\')
            return false;
        const std::string_view word = math_word_at(tex, i);
        return math_rewrite_of(word) != nullptr && tex.substr(i + 1 + word.size()).starts_with('{');
    });
    if (at == offsets.end())
        return std::string(tex);
    const std::string_view word     = math_word_at(tex, *at);
    const MathRewrite&     rewrite  = *math_rewrite_of(word);
    const std::string_view from     = tex.substr(*at + 1 + word.size());
    const auto             argument = parse::braced()(parse::cursor{from});
    if (!argument)
        return std::string(tex);
    // The argument is mathematics in its turn, `\bigoh{\tcode{N}}`, as is
    // what follows it.
    return std::string(tex.substr(0, *at)) + std::string(rewrite.opening) + portable_math(argument->value) +
           std::string(rewrite.closing) + portable_math(argument->rest.remaining());
}

namespace {

constexpr std::string_view kGrammarEnvironments[]{"bnf", "ncbnf", "ncrebnf", "ncsimplebnf"};

// A macro of a grammar, and what its argument prints between: `before`, the
// argument (rewritten in its turn), `after`.
struct GrammarRewrite {
    std::string_view macro;
    std::string_view before;
    std::string_view after;
};
constexpr GrammarRewrite kGrammarRewrites[]{{"nontermdef", "", ":"},
                                            {"fmtnontermdef", "", ":"},
                                            {"locnontermdef", "", ":"},
                                            {"renontermdef", "", "::"},
                                            {"opt", "", "_opt"},
                                            {"terminal", "", ""},
                                            {"textnormal", "", ""},
                                            {"textbf", "", ""},
                                            {"textit", "", ""},
                                            {"descr", "", ""},
                                            {"tcode", "", ""},
                                            {"keyword", "", ""},
                                            {"placeholder", "", ""},
                                            {"exposid", "", ""},
                                            {"grammarterm", "", ""},
                                            {"regrammarterm", "", ""},
                                            {"fmtgrammarterm", "", ""},
                                            {"locgrammarterm", "", ""},
                                            {"mname", "__", "__"}};

// A macro of a grammar that takes no argument, and what it prints.
struct GrammarSymbol {
    std::string_view macro;
    std::string_view text;
};
constexpr GrammarSymbol kGrammarSymbols[]{// iostreams.tex defines it as an `\impldef`, which prints this.
                                          {"impldefrootname", "implementation-defined"},
                                          {"caret", "^"},
                                          {"ldots", "..."}};

std::string rewrite_grammar(std::string_view tex);

// What `rest`, which follows a backslash, opens: the text it prints and what
// is left of `rest` after it. A macro with no rewrite stays as written.
struct Printed {
    std::string      text;
    std::string_view rest;
};

Printed print_grammar_macro(std::string_view rest) {
    const auto letters = static_cast<std::size_t>(std::ranges::find_if_not(rest, is_math_letter) - rest.begin());
    // A control symbol, `\{` or `\%`, is the character.
    if (letters == 0) {
        constexpr std::string_view kEscaped = "{}%#&_$";
        if (!rest.empty() && kEscaped.contains(rest.front()))
            return {std::string(rest.substr(0, 1)), rest.substr(1)};
        return {"\\", rest};
    }
    const std::string_view word  = rest.substr(0, letters);
    std::string_view       after = rest.substr(letters);
    // `\br` ends a line; one the source ends there needs no second break.
    if (word == "br")
        return {after.empty() || after.starts_with('\n') ? "" : "\n", after};
    if (const auto symbol = std::ranges::find(kGrammarSymbols, word, &GrammarSymbol::macro);
        symbol != std::end(kGrammarSymbols))
        return {std::string(symbol->text), after.starts_with("{}") ? after.substr(2) : after};
    const auto argument = parse::braced()(parse::cursor{after});
    if (!argument)
        return {"\\" + std::string(word), after};
    after = argument->rest.remaining();
    // `\ucode{4dc0}` and `\unicode{1f921}{clown face}`, as the draft prints
    // them.
    const auto upper = [](std::string_view text) {
        return text | std::views::transform([](char c) {
                   return static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
               }) |
               std::ranges::to<std::string>();
    };
    if (word == "ucode")
        return {"U+" + upper(argument->value), after};
    if (word == "unicode") {
        const auto name = parse::braced()(parse::cursor{after});
        if (name)
            return {"U+" + upper(argument->value) + ' ' + upper(name->value), name->rest.remaining()};
    }
    const auto rewrite = std::ranges::find(kGrammarRewrites, word, &GrammarRewrite::macro);
    if (rewrite == std::end(kGrammarRewrites))
        return {"\\" + std::string(word) + '{' + rewrite_grammar(argument->value) + '}', after};
    // `\grammarterm{x}{s}`, the plural, runs its second argument on.
    std::string suffix;
    if (word.ends_with("grammarterm")) {
        if (const auto plural = parse::braced()(parse::cursor{after})) {
            suffix = plural->value;
            after  = plural->rest.remaining();
        }
    }
    return {std::string(rewrite->before) + rewrite_grammar(argument->value) + std::string(rewrite->after) + suffix,
            after};
}

std::string rewrite_grammar(std::string_view tex) {
    const std::size_t at = tex.find('\\');
    if (at == std::string_view::npos)
        return std::string(tex);
    const Printed printed = print_grammar_macro(tex.substr(at + 1));
    return std::string(tex.substr(0, at)) + printed.text + rewrite_grammar(printed.rest);
}

// The typeset reading of a grammar, `grammar_lines`: the lines so far, and the
// one being read.
struct GrammarReading {
    std::vector<GrammarLine>  lines;
    std::vector<GrammarPiece> pieces;
    std::size_t               deeper     = 0; // the line's `\bnfindent`s
    bool                      definition = false;
    bool                      spaced     = false; // white space is waiting
    bool                      open       = false; // the last piece takes more text
};

void end_grammar_line(GrammarReading& reading) {
    if (!reading.pieces.empty()) {
        const std::size_t level = reading.definition || reading.lines.empty() ? 0 : 1;
        reading.lines.push_back(GrammarLine{level + reading.deeper, std::exchange(reading.pieces, {})});
    }
    reading.deeper     = 0;
    reading.definition = false;
    reading.spaced     = false;
    reading.open       = false;
}

void put_grammar_text(GrammarReading& reading, GrammarKind kind, std::string_view given) {
    // Small capitals are made of lower-case letters.
    std::string text(given);
    if (kind == GrammarKind::SmallCaps)
        std::ranges::transform(
            text, text.begin(), [](char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); });
    if (reading.open && !reading.pieces.empty() && reading.pieces.back().kind == kind) {
        reading.pieces.back().text += std::format("{}{}", reading.spaced ? " " : "", text);
    } else {
        reading.pieces.push_back(GrammarPiece{kind, text, reading.spaced && !reading.pieces.empty(), false});
    }
    reading.spaced = false;
    reading.open   = true;
}

bool read_grammar(std::string_view tex, GrammarKind kind, GrammarReading& reading);

// A macro's argument, a piece or more of its own.
bool read_grammar_argument(std::string_view tex, GrammarKind kind, GrammarReading& reading) {
    reading.open    = false;
    const bool read = read_grammar(tex, kind, reading);
    reading.open    = false;
    return read;
}

// A macro of one argument whose words are of one kind, and what it prints
// around them.
struct GrammarRole {
    std::string_view macro;
    GrammarKind      kind;
    std::string_view before;
    std::string_view after;
};
constexpr GrammarRole kGrammarRoles[]{{"terminal", GrammarKind::Terminal, "", ""},
                                      {"tcode", GrammarKind::Terminal, "", ""},
                                      {"keyword", GrammarKind::Terminal, "", ""},
                                      {"exposid", GrammarKind::Terminal, "", ""},
                                      {"mname", GrammarKind::Terminal, "__", "__"},
                                      {"xname", GrammarKind::Terminal, "__", ""},
                                      {"textnormal", GrammarKind::Prose, "", ""},
                                      {"descr", GrammarKind::Prose, "", ""},
                                      {"textbf", GrammarKind::Strong, "", ""},
                                      {"uname", GrammarKind::SmallCaps, "", ""},
                                      {"textit", GrammarKind::Nonterminal, "", ""},
                                      {"placeholder", GrammarKind::Nonterminal, "", ""},
                                      {"grammarterm", GrammarKind::Nonterminal, "", ""},
                                      {"regrammarterm", GrammarKind::Nonterminal, "", ""},
                                      {"fmtgrammarterm", GrammarKind::Nonterminal, "", ""},
                                      {"locgrammarterm", GrammarKind::Nonterminal, "", ""}};

// The macros that name what a grammar defines, and the mark after the name.
constexpr GrammarSymbol kGrammarDefinitions[]{
    {"nontermdef", ":"}, {"fmtnontermdef", ":"}, {"locnontermdef", ":"}, {"renontermdef", "::"}};

// The symbols `preformatted_text` leaves as written that have a character.
constexpr GrammarSymbol kTypesetSymbols[]{{"dotsc", "..."}, {"textbackslash", "\\"}};

// What `rest`, which follows a backslash, opens, read into `reading`: what is
// left of `rest` after it, or nothing where the macro is not known.
std::optional<std::string_view> read_grammar_macro(std::string_view rest, GrammarKind kind, GrammarReading& reading) {
    const auto letters = static_cast<std::size_t>(std::ranges::find_if_not(rest, is_math_letter) - rest.begin());
    if (letters == 0) {
        constexpr std::string_view kEscaped = "{}%#&_$~^";
        if (rest.empty())
            return std::nullopt;
        if (kEscaped.contains(rest.front()))
            put_grammar_text(reading, kind, rest.substr(0, 1));
        else if (rest.front() == ' ' || rest.front() == ',' || rest.front() == '\n')
            reading.spaced = true;
        else if (rest.front() != '-') // `\-` is where a word may break
            return std::nullopt;
        return rest.substr(1);
    }
    const std::string_view word  = rest.substr(0, letters);
    std::string_view       after = rest.substr(letters);
    if (word == "br") {
        end_grammar_line(reading);
        return after;
    }
    if (word == "bnfindent") {
        ++reading.deeper;
        return after;
    }
    if (word == "quad") {
        reading.spaced = true;
        return after;
    }
    const auto symbol = [&](std::span<const GrammarSymbol> symbols) -> std::optional<std::string_view> {
        const auto found = std::ranges::find(symbols, word, &GrammarSymbol::macro);
        if (found == symbols.end())
            return std::nullopt;
        put_grammar_text(reading, kind, found->text);
        return after.starts_with("{}") ? after.substr(2) : after;
    };
    if (const auto left = symbol(kGrammarSymbols))
        return left;
    if (const auto left = symbol(kTypesetSymbols))
        return left;

    const auto argument = parse::braced()(parse::cursor{after});
    if (!argument)
        return std::nullopt;
    after                        = argument->rest.remaining();
    const std::string_view value = argument->value;
    const auto             upper = [](std::string_view text) {
        return text | std::views::transform([](char c) {
                   return static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
               }) |
               std::ranges::to<std::string>();
    };
    if (word == "indextext") // an index entry prints nothing
        return after;
    if (word == "ucode") {
        put_grammar_text(reading, kind, "U+" + upper(value));
        return after;
    }
    if (word == "unicode") {
        const auto name = parse::braced()(parse::cursor{after});
        if (!name)
            return std::nullopt;
        put_grammar_text(reading, kind, "U+" + upper(value));
        reading.spaced = true;
        if (!read_grammar_argument(name->value, GrammarKind::SmallCaps, reading))
            return std::nullopt;
        return name->rest.remaining();
    }
    if (word == "opt") {
        const std::size_t before = reading.pieces.size();
        if (!read_grammar_argument(value, kind, reading) || reading.pieces.size() == before)
            return std::nullopt;
        reading.pieces.back().optional = true;
        return after;
    }
    if (const auto defined = std::ranges::find(kGrammarDefinitions, word, &GrammarSymbol::macro);
        defined != std::end(kGrammarDefinitions)) {
        reading.definition = reading.definition || reading.pieces.empty();
        if (!read_grammar_argument(value, GrammarKind::Nonterminal, reading))
            return std::nullopt;
        put_grammar_text(reading, GrammarKind::Prose, defined->text);
        reading.open = false;
        return after;
    }
    const auto role = std::ranges::find(kGrammarRoles, word, &GrammarRole::macro);
    if (role == std::end(kGrammarRoles))
        return std::nullopt;
    const std::string body = std::format("{}{}{}", role->before, value, role->after);
    if (!read_grammar_argument(body, role->kind, reading))
        return std::nullopt;
    // `\grammarterm{x}{s}`, the plural, runs its second argument on.
    if (word.ends_with("grammarterm") && !reading.pieces.empty()) {
        if (const auto plural = parse::braced()(parse::cursor{after})) {
            reading.pieces.back().text += plural->value;
            return plural->rest.remaining();
        }
    }
    return after;
}

bool read_grammar(std::string_view tex, GrammarKind kind, GrammarReading& reading) {
    constexpr std::string_view kSpace   = " \t\r\n~";
    constexpr std::string_view kSpecial = " \t\r\n~%{}$&\\";
    if (tex.empty())
        return true;
    const std::size_t end = std::min(tex.find_first_not_of(kSpace), tex.size());
    if (end != 0) {
        // A blank line ends a line, as `\br` does.
        if (std::ranges::count(tex.substr(0, end), '\n') > 1) {
            end_grammar_line(reading);
        } else {
            reading.spaced = true;
            reading.open   = reading.open && kind != GrammarKind::Nonterminal;
        }
        return read_grammar(tex.substr(end), kind, reading);
    }
    // A comment, to the end of its line.
    if (tex.front() == '%')
        return read_grammar(tex.substr(std::min(tex.find('\n'), tex.size() - 1) + 1), kind, reading);
    if (tex.front() == '\\') {
        const auto rest = read_grammar_macro(tex.substr(1), kind, reading);
        return rest && read_grammar(*rest, kind, reading);
    }
    // A group of its own, or mathematics.
    if (kSpecial.contains(tex.front()))
        return false;
    const std::size_t word = std::min(tex.find_first_of(kSpecial), tex.size());
    put_grammar_text(reading, kind, tex.substr(0, word));
    return read_grammar(tex.substr(word), kind, reading);
}

} // namespace

bool is_grammar_environment(std::string_view name) { return std::ranges::contains(kGrammarEnvironments, name); }

bool is_environment_block(std::string_view name) { return name == "outputblock" || is_grammar_environment(name); }

std::string preformatted_text(const EnvironmentBlock& block) {
    return is_grammar_environment(block.environment) ? rewrite_grammar(block.text) : block.text;
}

std::optional<std::vector<GrammarLine>> grammar_lines(const EnvironmentBlock& block) {
    GrammarReading reading;
    if (!is_grammar_environment(block.environment) || !read_grammar(block.text, GrammarKind::Nonterminal, reading))
        return std::nullopt;
    end_grammar_line(reading);
    return std::move(reading.lines);
}

CodeText range_code(const RangeInline& range) {
    const RangeFrame frame = range_frame(range.kind);
    CodeText         code{std::string(frame.opening), {}};
    append_code(code, range.first);
    code.text += frame.separator;
    append_code(code, range.last);
    code.text += frame.closing;
    return code;
}

std::string_view      change_name(Change c) { return kChangeNames[c]; }
std::optional<Change> change_from_name(std::string_view s) { return enumerator_named(kChangeNames, s); }

namespace {

// `change_of`'s dispatch (decision visitation-rules: named struct, Node has
// four alternatives).
struct ChangeOf {
    Change operator()(const Section& s) const { return s.change; }
    Change operator()(const Synopsis& s) const { return s.change; }
    Change operator()(const SpecItem& s) const { return s.change; }
    Change operator()(const FreeParagraph& s) const { return s.change; }
};

// `with_change`'s dispatch, consuming its argument by move.
struct WithChange {
    Change change;

    Node operator()(Section&& s) const {
        s.change = change;
        return std::move(s);
    }
    Node operator()(Synopsis&& s) const {
        s.change = change;
        return std::move(s);
    }
    Node operator()(SpecItem&& s) const {
        s.change = change;
        return std::move(s);
    }
    Node operator()(FreeParagraph&& s) const {
        s.change = change;
        return std::move(s);
    }
};

} // namespace

namespace {

// tables.tex, the environments a `Table` can be. The ones it leaves out take
// arguments of a shape of their own (`tokentable`, `LibEffTab`), set their
// columns by other macros (`multicolfloattable`), or are `Table2D`
// (`lib2dtab2`).
constexpr auto                                    kEffects = std::array{"Element"sv, "Effect(s) if set"sv, ""sv};
constexpr auto                                    kMeaning = std::array{"Element"sv, "Meaning"sv, ""sv};
constexpr auto                                    kValue   = std::array{"Element"sv, "Value"sv, ""sv};
constexpr auto                                    kErrors  = std::array{"Value"sv, "Error condition"sv, ""sv};
inline constexpr std::array<TableEnvironment, 28> kTableEnvironments{{
    {.name = "floattable", .layout = true},
    {.name = "concepttable", .layout = true},
    {.name = "simpletypetable", .layout = true},
    {.name = "LongTable", .layout = true, .breaks_pages = true},
    {.name     = "libsumtab",
     .columns  = 3,
     .headings = TableHeadings::BuiltIn,
     .option   = true,
     .built_in = {""sv, "Subclause"sv, "Header"sv}},
    {.name = "libtab2", .columns = 2, .headings = TableHeadings::Arguments, .layout = true},
    {.name = "longlibtab2", .columns = 2, .headings = TableHeadings::Arguments, .layout = true},
    {.name = "libefftab", .columns = 2, .headings = TableHeadings::BuiltIn, .built_in = kEffects},
    {.name = "longlibefftab", .columns = 2, .headings = TableHeadings::BuiltIn, .built_in = kEffects},
    {.name = "libefftabmean", .columns = 2, .headings = TableHeadings::BuiltIn, .built_in = kMeaning},
    {.name = "libefftabvalue", .columns = 2, .headings = TableHeadings::BuiltIn, .built_in = kValue},
    {.name = "longlibefftabvalue", .columns = 2, .headings = TableHeadings::BuiltIn, .built_in = kValue},
    {.name = "liberrtab", .columns = 2, .headings = TableHeadings::BuiltIn, .built_in = kErrors},
    {.name = "longliberrtab", .columns = 2, .headings = TableHeadings::BuiltIn, .built_in = kErrors},
    {.name = "shortlibreqtab2", .columns = 2},
    {.name = "libreqtab2", .columns = 2, .breaks_pages = true},
    {.name = "libreqtab2a", .columns = 2, .breaks_pages = true},
    {.name = "libreqtab2b", .columns = 2, .breaks_pages = true},
    {.name = "libreqtab3", .columns = 3, .breaks_pages = true},
    {.name = "libreqtab3a", .columns = 3, .breaks_pages = true},
    {.name = "libreqtab3b", .columns = 3, .breaks_pages = true},
    {.name = "libreqtab3e", .columns = 3, .breaks_pages = true},
    {.name = "libreqtab3f", .columns = 3, .breaks_pages = true},
    {.name = "libreqtab4a", .columns = 4, .breaks_pages = true},
    {.name = "libreqtab4b", .columns = 4, .option = true, .breaks_pages = true},
    {.name = "libreqtab4c", .columns = 4, .breaks_pages = true},
    {.name = "libreqtab4d", .columns = 4, .breaks_pages = true},
    {.name = "libreqtab5", .columns = 5, .breaks_pages = true},
}};

// How many columns a LaTeX column layout has: a letter each, with the width
// in braces some take, and the lines between them. One with anything else in
// it (`@{}`, `>{...}`, `*{3}{l}`) is not counted.
std::size_t layout_columns(std::string_view layout) {
    std::size_t columns = 0;
    int         depth   = 0;
    // substrate generic algorithm: cursor scan over the layout: a brace group is skipped whole, so the depth is
    // the loop's state.
    for (const char c : layout) {
        depth += c == '{' ? 1 : c == '}' ? -1 : 0;
        if (depth > 0 || c == '}' || c == '|' || c == ' ')
            continue;
        if ((c < 'a' || c > 'z') && (c < 'A' || c > 'Z'))
            return 0;
        ++columns;
    }
    return columns;
}

} // namespace

const TableEnvironment* table_environment(std::string_view name) {
    const auto found = std::ranges::find(kTableEnvironments, name, &TableEnvironment::name);
    return found == kTableEnvironments.end() ? nullptr : &*found;
}

std::size_t table_columns(std::string_view environment, const std::optional<std::string>& layout) {
    const TableEnvironment* known = table_environment(environment);
    if (known != nullptr && known->columns != 0)
        return known->columns;
    return layout ? layout_columns(*layout) : 0;
}

bool table_breaks_pages(std::string_view environment, const std::optional<std::string>& option) {
    const TableEnvironment* known = table_environment(environment);
    return known != nullptr && known->breaks_pages && option != "floattable";
}

bool table_plain_headings(std::string_view environment, const std::optional<std::string>& layout) {
    return environment == "concepttable" || (layout && layout->contains('|'));
}

std::vector<Paragraph> table_headings(const Table& table) {
    if (const TableEnvironment* known = table_environment(table.environment);
        known != nullptr && known->headings == TableHeadings::BuiltIn)
        return known->built_in | std::views::take(known->columns) |
               std::views::transform([](std::string_view heading) {
                   return heading.empty() ? Paragraph{} : Paragraph{TextInline{std::string(heading)}};
               }) |
               std::ranges::to<std::vector>();
    // The rows of a heading that takes several say one phrase, a line at a
    // time: `Operational` over `semantics`.
    return std::ranges::fold_left(
        table.header, std::vector<Paragraph>{}, [](std::vector<Paragraph> headings, const TableRow& row) {
            headings.resize(std::max(headings.size(), row.cells.size()));
            // substrate generic algorithm: effect walk: each column's heading takes this row's words.
            for (auto&& [heading, cell] : std::views::zip(headings, row.cells)) {
                if (!heading.empty() && !cell.text.empty())
                    heading.emplace_back(TextInline{" "});
                heading.append_range(cell.text);
            }
            return headings;
        });
}

Change change_of(const Node& node) { return std::visit(foundation::overloaded{ChangeOf{}}, node); }

namespace {

// `block_change`'s dispatch over either body variant: the eight block kinds
// each carry a `change`, and the five informative ones are a subset.
struct BlockChange {
    Change operator()(const BodyParagraph& b) const { return b.change; }
    Change operator()(const Itemize& b) const { return b.change; }
    Change operator()(const Table2D& b) const { return b.change; }
    Change operator()(const Table1D& b) const { return b.change; }
    Change operator()(const EquivalentTo& b) const { return b.change; }
    Change operator()(const AuthoredCode& b) const { return b.change; }
    Change operator()(const Note& b) const { return b.change; }
    Change operator()(const Example& b) const { return b.change; }
    Change operator()(const Formula& b) const { return b.change; }
    Change operator()(const EnvironmentBlock& b) const { return b.change; }
    Change operator()(const Table& b) const { return b.change; }
};

} // namespace

Change block_change(const BodyBlock& block) { return std::visit(foundation::overloaded{BlockChange{}}, block); }
Change block_change(const InformativeBlock& block) { return std::visit(foundation::overloaded{BlockChange{}}, block); }

namespace {

// `opens_paragraph`'s dispatch over the eight block kinds.
struct OpensParagraph {
    bool operator()(const BodyParagraph& b) const { return !b.continuation; }
    bool operator()(const Itemize& b) const { return b.opens_paragraph; }
    bool operator()(const Table2D& b) const { return b.opens_paragraph; }
    bool operator()(const Table1D& b) const { return b.opens_paragraph; }
    bool operator()(const EquivalentTo&) const { return true; }
    bool operator()(const AuthoredCode& b) const { return b.opens_paragraph; }
    bool operator()(const Note& b) const { return b.opens_paragraph; }
    bool operator()(const Example& b) const { return b.opens_paragraph; }
    bool operator()(const Formula& b) const { return b.opens_paragraph; }
    bool operator()(const EnvironmentBlock& b) const { return b.opens_paragraph; }
    bool operator()(const Table& b) const { return b.opens_paragraph; }
};

} // namespace

bool opens_paragraph(const BodyBlock& block) { return std::visit(foundation::overloaded{OpensParagraph{}}, block); }

bool is_continuation(const BodyBlock& block) {
    const auto* paragraph = std::get_if<BodyParagraph>(&block);
    return paragraph != nullptr && paragraph->continuation;
}

Node with_change(Node node, Change change) {
    return std::visit(foundation::overloaded{WithChange{change}}, std::move(node));
}

std::vector<Node> all_marked(std::vector<Node> nodes, Change change) {
    std::ranges::transform(
        nodes, nodes.begin(), [change](Node& node) { return with_change(std::move(node), change); });
    return nodes;
}

namespace {
// What `walker` finds in a list item or a table cell: its own paragraph when
// `Leaf` is a paragraph, then what the same walker finds in the blocks after
// it. Each walker passes itself, so it keeps the caller's choice about
// informative blocks, and its code is read as a body's is (issue #469).
template <class Leaf, class Walker>
std::vector<const Leaf*> item_leaves(const ListItem& item, const Walker& walker) {
    std::vector<const Leaf*> leaves;
    if constexpr (std::same_as<Leaf, Paragraph>)
        leaves.push_back(&item.text);
    leaves.append_range(
        item.blocks | std::views::transform([&walker](const BodyBlock& block) { return std::visit(walker, block); }) |
        std::views::join);
    return leaves;
}

// The same for each item of a list.
template <class Leaf, class Walker>
std::vector<const Leaf*> list_leaves(const Itemize& list, const Walker& walker) {
    return list.items |
           std::views::transform([&walker](const ListItem& item) { return item_leaves<Leaf>(item, walker); }) |
           std::views::join | std::ranges::to<std::vector>();
}

// And for each cell of a table's heading rows and rows.
template <class Leaf, class Walker>
std::vector<const Leaf*> table_leaves(const Table& table, const Walker& walker) {
    const auto cells = [&walker](const TableRow& row) {
        return row.cells |
               std::views::transform([&walker](const TableCell& cell) { return item_leaves<Leaf>(cell, walker); }) |
               std::views::join | std::ranges::to<std::vector>();
    };
    std::vector<const Leaf*> leaves =
        table.header | std::views::transform(cells) | std::views::join | std::ranges::to<std::vector>();
    leaves.append_range(table.rows | std::views::transform(cells) | std::views::join);
    return leaves;
}

struct LeafParagraphs {
    std::vector<const Paragraph*> operator()(const BodyParagraph& p) const;
    std::vector<const Paragraph*> operator()(const Itemize& list) const;
    std::vector<const Paragraph*> operator()(const Table2D& t) const;
    std::vector<const Paragraph*> operator()(const Table1D& t) const;
    std::vector<const Paragraph*> operator()(const AuthoredCode&) const;
    std::vector<const Paragraph*> operator()(const Formula&) const { return {}; }
    std::vector<const Paragraph*> operator()(const EnvironmentBlock&) const { return {}; }
    std::vector<const Paragraph*> operator()(const Table& t) const;
    // A list item's blocks are a description body's (issue #389).
    std::vector<const Paragraph*> operator()(const EquivalentTo&) const { return {}; }
    std::vector<const Paragraph*> operator()(const Note& note) const { return body_leaves(note.body); }
    std::vector<const Paragraph*> operator()(const Example& example) const { return body_leaves(example.body); }
    std::vector<const Paragraph*> body_leaves(const InformativeBody& body) const {
        return body |
               std::views::transform([this](const InformativeBlock& block) { return std::visit(*this, block); }) |
               std::views::join | std::ranges::to<std::vector>();
    }
};

std::vector<const Paragraph*> LeafParagraphs::operator()(const BodyParagraph& p) const { return {&p.text}; }
std::vector<const Paragraph*> LeafParagraphs::operator()(const Itemize& list) const {
    return list_leaves<Paragraph>(list, *this);
}

std::vector<const Paragraph*> LeafParagraphs::operator()(const Table2D& t) const {
    std::vector<const Paragraph*> result{&t.caption, &t.column1, &t.column2};
    result.append_range(t.rows | std::views::transform([](const Table2DRow& row) {
                            return std::array{&row.header, &row.cell1, &row.cell2};
                        }) |
                        std::views::join);
    return result;
}

std::vector<const Paragraph*> LeafParagraphs::operator()(const Table1D& t) const {
    std::vector<const Paragraph*> result{&t.caption, &t.column1, &t.column2};
    result.append_range(
        t.rows | std::views::transform([](const Table1DRow& row) { return std::array{&row.cell1, &row.cell2}; }) |
        std::views::join);
    return result;
}

std::vector<const Paragraph*> LeafParagraphs::operator()(const Table& t) const {
    std::vector<const Paragraph*> result{&t.caption};
    result.append_range(table_leaves<Paragraph>(t, *this));
    return result;
}

std::vector<const Paragraph*> LeafParagraphs::operator()(const AuthoredCode&) const { return {}; }

std::vector<const Paragraph*> informative_paragraphs(const InformativeBody& body);
std::vector<const CodeText*>  informative_code(const InformativeBody& body);

struct BlockParagraphs : LeafParagraphs {
    using LeafParagraphs::operator();
    bool                          include_informative;
    std::vector<const Paragraph*> operator()(const Itemize& list) const { return list_leaves<Paragraph>(list, *this); }
    std::vector<const Paragraph*> operator()(const Table& t) const {
        std::vector<const Paragraph*> result{&t.caption};
        result.append_range(table_leaves<Paragraph>(t, *this));
        return result;
    }
    std::vector<const Paragraph*> operator()(const EquivalentTo&) const;
    std::vector<const Paragraph*> operator()(const Note& note) const;
    std::vector<const Paragraph*> operator()(const Example& example) const;
};
std::vector<const Paragraph*> BlockParagraphs::operator()(const EquivalentTo&) const { return {}; }
std::vector<const Paragraph*> BlockParagraphs::operator()(const Note& note) const {
    return include_informative ? informative_paragraphs(note.body) : std::vector<const Paragraph*>{};
}
std::vector<const Paragraph*> BlockParagraphs::operator()(const Example& example) const {
    return include_informative ? informative_paragraphs(example.body) : std::vector<const Paragraph*>{};
}

struct LeafCode {
    std::vector<const CodeText*> operator()(const BodyParagraph&) const;
    std::vector<const CodeText*> operator()(const Itemize& list) const { return list_leaves<CodeText>(list, *this); }
    std::vector<const CodeText*> operator()(const Table2D&) const;
    std::vector<const CodeText*> operator()(const Table1D&) const;
    std::vector<const CodeText*> operator()(const AuthoredCode& code) const;
    std::vector<const CodeText*> operator()(const Formula&) const { return {}; }
    std::vector<const CodeText*> operator()(const EnvironmentBlock&) const { return {}; }
    std::vector<const CodeText*> operator()(const Table& t) const { return table_leaves<CodeText>(t, *this); }
    // A list item's blocks are a description body's (issue #389).
    std::vector<const CodeText*> operator()(const EquivalentTo& code) const { return {&code.code}; }
    std::vector<const CodeText*> operator()(const Note& note) const { return informative_code(note.body); }
    std::vector<const CodeText*> operator()(const Example& example) const { return informative_code(example.body); }
};
std::vector<const CodeText*> LeafCode::operator()(const BodyParagraph&) const { return {}; }
std::vector<const CodeText*> LeafCode::operator()(const Table2D&) const { return {}; }
std::vector<const CodeText*> LeafCode::operator()(const Table1D&) const { return {}; }
std::vector<const CodeText*> LeafCode::operator()(const AuthoredCode& code) const { return {&code.code}; }

struct BlockCode : LeafCode {
    using LeafCode::operator();
    bool                         include_informative;
    std::vector<const CodeText*> operator()(const Itemize& list) const { return list_leaves<CodeText>(list, *this); }
    std::vector<const CodeText*> operator()(const Table& t) const { return table_leaves<CodeText>(t, *this); }
    std::vector<const CodeText*> operator()(const Note& note) const;
    std::vector<const CodeText*> operator()(const Example& example) const;
};
std::vector<const CodeText*> BlockCode::operator()(const Note& note) const {
    return include_informative ? informative_code(note.body) : std::vector<const CodeText*>{};
}
std::vector<const CodeText*> BlockCode::operator()(const Example& example) const {
    return include_informative ? informative_code(example.body) : std::vector<const CodeText*>{};
}

std::vector<const Paragraph*> informative_paragraphs(const InformativeBody& body) {
    return body | std::views::transform([](const InformativeBlock& block) {
               return std::visit(foundation::overloaded{LeafParagraphs{}}, block);
           }) |
           std::views::join | std::ranges::to<std::vector>();
}
std::vector<const CodeText*> informative_code(const InformativeBody& body) {
    return body | std::views::transform([](const InformativeBlock& block) {
               return std::visit(foundation::overloaded{LeafCode{}}, block);
           }) |
           std::views::join | std::ranges::to<std::vector>();
}
} // namespace

std::vector<const Paragraph*> body_paragraphs(const DescriptionBody& body, bool include_informative) {
    return body | std::views::transform([include_informative](const BodyBlock& block) {
               return std::visit(foundation::overloaded{BlockParagraphs{{}, include_informative}}, block);
           }) |
           std::views::join | std::ranges::to<std::vector>();
}
std::map<std::string, std::string> let_bindings(const DescriptionBody& leading) {
    const auto found =
        body_paragraphs(leading, false) |
        std::views::transform([](const Paragraph* paragraph) { return let_sentence(without_index(*paragraph)); }) |
        std::views::filter([](const auto& bindings) { return bindings.has_value(); }) |
        std::views::transform([](const auto& bindings) { return *bindings; }) | std::views::join |
        std::ranges::to<std::vector>();
    std::map<std::string, std::string> out;
    std::ranges::for_each(found, [&](const auto& b) {
        if (std::ranges::count(found, b.first, &std::pair<std::string, std::string>::first) == 1)
            out.insert(b);
    });
    return out;
}

std::set<std::string> let_names(const DescriptionBody& leading) {
    const auto introduced = [](const Paragraph* source) -> std::vector<std::string> {
        const Paragraph paragraph = without_index(*source);
        if (const auto bindings = let_sentence(paragraph))
            return *bindings | std::views::keys | std::ranges::to<std::vector<std::string>>();
        if (paragraph.size() < 2)
            return {};
        const auto* let  = std::get_if<TextInline>(&paragraph[0]);
        const auto* name = std::get_if<CodeInline>(&paragraph[1]);
        if (let == nullptr || name == nullptr || let->text != "Let ")
            return {};
        return {name->code.text};
    };
    return body_paragraphs(leading, false) | std::views::transform(introduced) | std::views::join |
           std::ranges::to<std::set>();
}

std::vector<const CodeText*> body_code(const DescriptionBody& body, bool include_informative) {
    return body | std::views::transform([include_informative](const BodyBlock& block) {
               return std::visit(foundation::overloaded{BlockCode{{}, include_informative}}, block);
           }) |
           std::views::join | std::ranges::to<std::vector>();
}

DescriptionBody coalesce_itemizations(DescriptionBody body) {
    return std::ranges::fold_left(
        std::move(body) | std::views::as_rvalue, DescriptionBody{}, [](DescriptionBody out, BodyBlock block) {
            auto* next = std::get_if<Itemize>(&block);
            auto* last = out.empty() ? nullptr : std::get_if<Itemize>(&out.back());
            if (next != nullptr && last != nullptr && !next->opens_paragraph)
                last->items.append_range(std::move(next->items) | std::views::as_rvalue);
            else
                out.push_back(std::move(block));
            return out;
        });
}

TextInline text_piece(const TextInline& text, std::size_t begin, std::size_t end) {
    const bool last = end >= text.text.size();
    return TextInline{text.text.substr(begin, end - begin), text.hints | std::views::filter([&](const LayoutHint& h) {
                                                                return h.at >= begin &&
                                                                       (h.at < end || (last && h.at == end));
                                                            }) | std::views::transform([&](LayoutHint h) {
                                                                h.at -= begin;
                                                                return h;
                                                            }) | std::ranges::to<std::vector>()};
}

void append_text(TextInline& text, const TextInline& more) {
    const std::size_t shift = text.text.size();
    text.hints.append_range(more.hints | std::views::transform([&](LayoutHint h) {
                                h.at += shift;
                                return h;
                            }));
    text.text += more.text;
}

CodeText without_typesetting(CodeText code) {
    std::erase_if(code.spans, [](const Span& span) { return !is_wording(span); });
    std::ranges::for_each(code.spans, [](Span& span) { span.no_correction.reset(); });
    code.hints.clear();
    return code;
}

namespace {

// `without_typesetting`'s dispatch over the plain inline kinds: the five that
// carry typesetting lose it, and the rest are returned as they came.
struct TypesettingRemover {
    PlainInline operator()(TextInline v) const {
        v.hints.clear();
        return v;
    }
    PlainInline operator()(CodeInline v) const { return CodeInline{without_typesetting(std::move(v.code))}; }
    PlainInline operator()(RefInline v) const { return v; }
    PlainInline operator()(ConceptRef v) const {
        v.no_correction = false;
        v.in_tcode      = false;
        v.index.clear();
        v.hints.clear();
        return v;
    }
    PlainInline operator()(PlaceholderInline v) const {
        v.no_correction = false;
        v.hints.clear();
        return v;
    }
    // Where a requirement is defined is an index entry, which is not wording.
    PlainInline operator()(OldConceptRef v) const {
        v.hints.clear();
        if (v.form == OldConceptForm::Definition)
            v.form = OldConceptForm::Use;
        if (v.form == OldConceptForm::NewDefinition)
            v.form = OldConceptForm::New;
        return v;
    }
    PlainInline operator()(TableRef v) const { return v; }
    PlainInline operator()(RawInline v) const { return v; }
    // An index entry is not wording, and nor is where an adjective ends.
    PlainInline operator()(TermInline v) const {
        v.index.clear();
        v.adjective = 0;
        // substrate generic algorithm: effect walk: strips each piece of the term in place.
        std::ranges::for_each(v.content, [this](TermPiece& piece) {
            if (auto* text = std::get_if<TextInline>(&piece))
                text->hints.clear();
            else if (auto* code = std::get_if<CodeInline>(&piece))
                code->code = without_typesetting(std::move(code->code));
            else
                piece = std::get<OldConceptRef>((*this)(std::get<OldConceptRef>(piece)));
        });
        return v;
    }
    // An index entry is not wording (`is_wording`); an argument the phrase
    // prints is.
    PlainInline operator()(PhraseInline v) const {
        if (!phrase_prints_argument(v.phrase))
            v.index.clear();
        v.bare = false;
        return v;
    }
    PlainInline operator()(ElementNameInline v) const { return v; }
    PlainInline operator()(IndexInline v) const {
        return IndexInline{.latex       = std::move(v.latex),
                           .own_line    = false,
                           .after_text  = false,
                           .before_text = false,
                           .no_percent  = false,
                           .space_after = false,
                           .below_label = false};
    }
    PlainInline operator()(MathInline v) const {
        v.bare = false;
        return v;
    }
    // Which index entry a header's macro makes is not wording; the
    // subclause it refers to is printed, and is.
    PlainInline operator()(HeaderInline v) const {
        v.role = HeaderRole::Named;
        return v;
    }
    PlainInline operator()(RangeInline v) const {
        v.first = without_typesetting(std::move(v.first));
        v.last  = without_typesetting(std::move(v.last));
        return v;
    }
    PlainInline operator()(FootnoteInline v) const {
        // substrate generic algorithm: effect walk: maps each footnote piece in place.
        std::ranges::for_each(v.content, [this](FootnotePiece& piece) {
            std::visit([this](auto& p) { p = std::get<std::decay_t<decltype(p)>>((*this)(p)); }, piece);
        });
        return v;
    }
};

} // namespace

PlainInline without_typesetting(PlainInline piece) { return std::visit(TypesettingRemover{}, std::move(piece)); }

namespace {

// `leaf_inlines`' dispatch over every inline kind: nine are leaves and come
// back as they are, and the three that hold inlines give their contents'
// leaves. A footnote's pieces and a run's contents are different,
// non-recursive variants visited with this same visitor, so a term in a
// footnote in a run comes apart too. A new inline kind does not compile here
// until it is given a case, which is where it is said to be a leaf or not.
struct Leaves {
    using Result = std::vector<LeafInline>;

    Result operator()(const TextInline& v) const { return {v}; }
    Result operator()(const CodeInline& v) const { return {v}; }
    Result operator()(const RefInline& v) const { return {v}; }
    Result operator()(const ConceptRef& v) const { return {v}; }
    Result operator()(const PlaceholderInline& v) const { return {v}; }
    Result operator()(const OldConceptRef& v) const { return {v}; }
    Result operator()(const TableRef& v) const { return {v}; }
    Result operator()(const RawInline& v) const { return {v}; }
    Result operator()(const PhraseInline& v) const { return {v}; }
    Result operator()(const MathInline& v) const { return {v}; }
    Result operator()(const ElementNameInline& v) const { return {v}; }
    // An index entry is not seen.
    Result operator()(const IndexInline&) const { return {}; }
    // A header is the code it prints as, and the reference after it.
    Result operator()(const HeaderInline& v) const {
        Result leaves{CodeInline{header_code(v)}};
        if (!v.ref.empty())
            leaves.push_back(RefInline{v.ref});
        return leaves;
    }
    // A range is the code it prints as.
    Result operator()(const RangeInline& v) const { return {CodeInline{range_code(v)}}; }
    // A term's words and code.
    Result operator()(const TermInline& v) const {
        return v.content | std::views::transform([](const TermPiece& piece) {
                   return std::visit([](const auto& p) -> LeafInline { return p; }, piece);
               }) |
               std::ranges::to<Result>();
    }
    // A footnote's pieces, a term among them taken apart in its turn.
    Result operator()(const FootnoteInline& v) const {
        return v.content |
               std::views::transform([this](const FootnotePiece& piece) { return std::visit(*this, piece); }) |
               std::views::join | std::ranges::to<Result>();
    }
    // A changed run's contents: marked or not, they are prose of the paragraph.
    Result operator()(const ChangedInline& v) const {
        return v.inlines |
               std::views::transform([this](const PlainInline& piece) { return std::visit(*this, piece); }) |
               std::views::join | std::ranges::to<Result>();
    }
};

// `inline_text`'s dispatch over the leaf kinds.
struct LeafText {
    std::string operator()(const TextInline& v) const { return v.text; }
    std::string operator()(const CodeInline& v) const { return v.code.text; }
    std::string operator()(const RefInline& v) const { return v.stable_name; }
    std::string operator()(const ConceptRef& v) const { return v.name; }
    std::string operator()(const PlaceholderInline& v) const { return v.text; }
    std::string operator()(const OldConceptRef& v) const { return v.name; }
    std::string operator()(const TableRef& v) const { return v.stable_name; }
    std::string operator()(const RawInline& v) const { return v.latex; }
    std::string operator()(const PhraseInline& v) const { return phrase_text(v); }
    std::string operator()(const MathInline& v) const { return v.tex; }
    std::string operator()(const ElementNameInline& v) const { return std::string(element_name(v.element)); }
};

std::string leaves_text(const std::vector<LeafInline>& leaves) {
    return leaves | std::views::transform([](const LeafInline& leaf) { return inline_text(leaf); }) |
           std::views::join | std::ranges::to<std::string>();
}

} // namespace

std::vector<LeafInline> leaf_inlines(const PlainInline& piece) { return std::visit(Leaves{}, piece); }
std::vector<LeafInline> leaf_inlines(const Inline& piece) { return std::visit(Leaves{}, piece); }
std::vector<LeafInline> leaf_inlines(const Paragraph& paragraph) {
    return paragraph | std::views::transform([](const Inline& piece) { return leaf_inlines(piece); }) |
           std::views::join | std::ranges::to<std::vector>();
}

std::string inline_text(const LeafInline& leaf) { return std::visit(LeafText{}, leaf); }
std::string inline_text(const PlainInline& piece) { return leaves_text(leaf_inlines(piece)); }
std::string paragraph_text(const Paragraph& paragraph) { return leaves_text(leaf_inlines(paragraph)); }

std::optional<std::size_t> index_macro_length(std::string_view text) {
    if (!text.starts_with("\\index"))
        return std::nullopt;
    const auto name_end = std::ranges::find_if_not(
        text.substr(1), [](char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0; });
    const auto name = static_cast<std::size_t>(name_end - text.begin());
    // Where the group that opens at `at` ends: its braces balance, and an
    // escaped character is no brace.
    const auto group_end = [text](std::size_t at, char open, char close) -> std::optional<std::size_t> {
        if (at >= text.size() || text[at] != open)
            return std::nullopt;
        struct Scan {
            int                        depth   = 0;
            bool                       escaped = false;
            std::optional<std::size_t> end     = std::nullopt;
        };
        const auto step = [open, close](Scan scan, const auto& placed) {
            const auto [offset, c] = placed;
            if (scan.end)
                return scan;
            if (scan.escaped)
                scan.escaped = false;
            else if (c == '\\')
                scan.escaped = true;
            else if (c == open)
                ++scan.depth;
            else if (c == close && --scan.depth == 0)
                scan.end = static_cast<std::size_t>(offset) + 1;
            return scan;
        };
        const Scan scan = std::ranges::fold_left(std::views::enumerate(text.substr(at)), Scan{}, step);
        return scan.end ? std::optional{at + *scan.end} : std::nullopt;
    };
    // `\index[libraryindex]{...}` names its index first.
    const std::size_t          options = group_end(name, '[', ']').value_or(name);
    std::optional<std::size_t> end     = group_end(options, '{', '}');
    // substrate generic algorithm: effect walk: each further argument moves the end along.
    for (auto next = end; next; next = group_end(*end, '{', '}'))
        end = next;
    return end;
}

bool is_index_only(const Paragraph& paragraph) {
    return !paragraph.empty() && std::ranges::all_of(paragraph, [](const Inline& piece) {
        return std::holds_alternative<IndexInline>(piece);
    });
}

Paragraph without_index(const Paragraph& paragraph) {
    const auto is_index = [](const Inline& piece) { return std::holds_alternative<IndexInline>(piece); };
    if (std::ranges::none_of(paragraph, is_index))
        return paragraph;
    Paragraph out = std::ranges::fold_left(paragraph, Paragraph{}, [&](Paragraph so_far, const Inline& piece) {
        if (is_index(piece))
            return so_far;
        const auto* text = std::get_if<TextInline>(&piece);
        auto*       last = so_far.empty() ? nullptr : std::get_if<TextInline>(&so_far.back());
        if (text != nullptr && last != nullptr)
            append_text(*last, *text);
        else
            so_far.push_back(piece);
        return so_far;
    });
    // The space before an entry at the end separated nothing from the text.
    if (auto* last = out.empty() ? nullptr : std::get_if<TextInline>(&out.back());
        last != nullptr && is_index(paragraph.back()) && last->hints.empty())
        last->text.erase(last->text.find_last_not_of(' ') + 1);
    return out;
}

bool has_description(const ItemDescr& d) { return !d.leading.empty() || !d.elements.empty(); }

void canonicalize(ItemDescr& d) {
    // Within one kind (design §5.2), a derived element sorts ahead of
    // an authored one ("derived conjuncts first, authored prose appended"),
    // so the secondary key is `!derived` -- `derived` sorts as 0, ahead of
    // an authored element's 1. Stable, so two elements that tie on both keys
    // (both derived, or both authored -- not produced today, but not ruled
    // out) keep their relative order.
    std::stable_sort(
        d.elements.begin(), d.elements.end(), [](const DescriptionElement& a, const DescriptionElement& b) {
            return std::pair(canonical_rank(a.kind), !a.derived) < std::pair(canonical_rank(b.kind), !b.derived);
        });
}

} // namespace beman::specgen::ir
