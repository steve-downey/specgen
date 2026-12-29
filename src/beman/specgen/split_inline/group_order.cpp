// src/beman/specgen/split_inline/group_order.cpp                  -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/split_inline/group_order.hpp>

#include <beman/specgen/split_inline/edits.hpp>
#include <beman/specgen/split_inline/rewrite.hpp>
#include <beman/specgen/synopsis_order.hpp>

#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
#include <clang/AST/DeclBase.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclFriend.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/Basic/SourceLocation.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Frontend/ASTUnit.h>
#include <llvm/Support/Casting.h>

#include <algorithm>
#include <cstddef>
#include <format>
#include <iterator>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace beman::specgen::split_inline {

namespace {

constexpr std::string_view kBlank = " \t\r\n";

std::string_view trimmed(std::string_view s) {
    const std::size_t first = s.find_first_not_of(kBlank);
    if (first == std::string_view::npos)
        return {};
    return s.substr(first, s.find_last_not_of(kBlank) - first + 1);
}

bool is_access_specifier(std::string_view line) {
    const std::string_view t = trimmed(line);
    return t == "public:" || t == "protected:" || t == "private:";
}

// Where each line of [begin, end) starts, and `end` after them.
std::vector<unsigned> line_starts(std::string_view source, unsigned begin, unsigned end) {
    std::vector<unsigned> starts{begin};
    std::ranges::copy(std::views::iota(begin, end) | std::views::filter([&](unsigned at) {
                          return source[at] == '\n' && at + 1 < end;
                      }) | std::views::transform([](unsigned at) { return at + 1; }),
                      std::back_inserter(starts));
    starts.push_back(end);
    return starts;
}

// A group of a class body, or the lines of a run above its first group.
struct Chunk {
    unsigned                   begin = 0;
    unsigned                   end   = 0;
    std::optional<std::size_t> rank; // nothing for a title the table does not know
};

// A known group and the groups of unknown title under it, which travel with it.
struct Unit {
    unsigned    begin = 0;
    unsigned    end   = 0;
    std::size_t rank  = 0;
};

// The text of [begin, end) with the edits that lie inside it applied.
std::string edited(std::string_view source, unsigned begin, unsigned end, const std::vector<Edit>& edits) {
    std::vector<Edit> inside;
    std::ranges::copy(
        edits | std::views::filter([&](const Edit& e) { return e.begin >= begin && e.end <= end; }) |
            std::views::transform([&](const Edit& e) { return Edit{e.begin - begin, e.end - begin, e.text}; }),
        std::back_inserter(inside));
    return apply_edits(source.substr(begin, end - begin), inside);
}

std::string without_trailing_blank(std::string text) {
    text.erase(text.find_last_not_of(kBlank) + 1);
    return text;
}

class Orderer {
  public:
    explicit Orderer(std::string_view source) : source_(source) {}

    // The edits for `body` and the classes nested in it.
    std::vector<Edit> order(const ClassBody& body) {
        std::vector<Edit> nested;
        // substrate generic algorithm: tree walk: orders the classes nested in this one first.
        std::ranges::for_each(
            body.nested, [&](const ClassBody& inner) { std::ranges::copy(order(inner), std::back_inserter(nested)); });
        const std::size_t first_line = source_.find('\n', body.begin);
        if (first_line == std::string_view::npos || first_line + 1 >= body.end)
            return nested;
        // The body's whole lines: from the line after the opening brace to
        // the start of the line the closing brace is on.
        const unsigned begin = static_cast<unsigned>(first_line + 1);
        const unsigned end   = static_cast<unsigned>(source_.rfind('\n', body.end) + 1);
        if (end <= begin)
            return nested;

        const std::vector<unsigned> starts   = line_starts(source_, begin, end);
        const auto                  own_line = [&](unsigned at) {
            return std::ranges::none_of(body.nested,
                                        [&](const ClassBody& inner) { return at > inner.begin && at <= inner.end; });
        };
        const auto line_at = [&](unsigned at) {
            const auto next = std::ranges::upper_bound(starts, at);
            return source_.substr(at, *next - at);
        };
        // The runs: the body's lines between one access specifier and the next.
        std::vector<unsigned> bounds{begin};
        std::ranges::copy(starts | std::views::take(starts.size() - 1) | std::views::filter([&](unsigned at) {
                              return own_line(at) && is_access_specifier(line_at(at));
                          }),
                          std::back_inserter(bounds));
        bounds.push_back(end);

        std::vector<Edit> edits;
        bool              refused = false;
        // substrate generic algorithm: effect walk: orders each run between two bounds, until one is refused.
        std::ranges::for_each(bounds | std::views::pairwise, [&](const auto& run) {
            if (refused)
                return;
            const auto [from, to]          = run;
            const std::optional<Edit> edit = order_run(body, starts, own_line, line_at, from, to, nested, refused);
            if (edit)
                edits.push_back(*edit);
        });
        if (refused)
            return nested; // the class is left as written; the classes nested in it are not
        // What a run's edit rewrote, it rewrote with the nested edits inside it.
        std::ranges::copy(nested | std::views::filter([&](const Edit& n) {
                              return std::ranges::none_of(
                                  edits, [&](const Edit& e) { return n.begin >= e.begin && n.end <= e.end; });
                          }),
                          std::back_inserter(edits));
        std::ranges::sort(edits, {}, &Edit::begin);
        return edits;
    }

    std::vector<Refusal> refusals() && { return std::move(refusals_); }
    unsigned             moved() const { return moved_; }

  private:
    std::optional<Edit> order_run(const ClassBody&             body,
                                  const std::vector<unsigned>& starts,
                                  const auto&                  own_line,
                                  const auto&                  line_at,
                                  unsigned                     run_begin,
                                  unsigned                     run_end,
                                  const std::vector<Edit>&     nested,
                                  bool&                        refused) {
        // The headings of the run, in order.
        std::vector<Chunk> chunks;
        std::ranges::for_each(
            starts | std::views::filter([&](unsigned at) { return at >= run_begin && at < run_end && own_line(at); }),
            [&](unsigned at) {
                const std::optional<synopsis_order::Group> group = synopsis_order::group_heading(line_at(at));
                if (!group)
                    return;
                if (!chunks.empty())
                    chunks.back().end = at;
                chunks.push_back({at, run_end, synopsis_order::group_rank(group->title)});
            });
        // A unit opens at each group of a known title.
        std::vector<Unit> units;
        std::ranges::for_each(chunks, [&](const Chunk& chunk) {
            if (chunk.rank)
                units.push_back({chunk.begin, chunk.end, *chunk.rank});
            else if (!units.empty())
                units.back().end = chunk.end;
        });
        std::vector<Unit> sorted = units;
        std::ranges::stable_sort(sorted, {}, &Unit::rank);
        const auto same_place = [](const Unit& a, const Unit& b) { return a.begin == b.begin; };
        if (std::ranges::equal(units, sorted, same_place))
            return std::nullopt;

        const unsigned area_begin = units.front().begin;
        const auto     holds_data = [&](const Unit& unit) {
            return std::ranges::any_of(body.fields,
                                       [&](unsigned field) { return field >= unit.begin && field < unit.end; });
        };
        if (!std::ranges::equal(
                units | std::views::filter(holds_data), sorted | std::views::filter(holds_data), same_place)) {
            refuse(body,
                   "ordering its groups would change the order of its non-static data members, which is their "
                   "initialization order and the class's layout");
            refused = true;
            return std::nullopt;
        }
        if (std::ranges::any_of(starts, [&](unsigned at) {
                return at >= area_begin && at < run_end && own_line(at) && trimmed(line_at(at)).starts_with('#');
            })) {
            refuse(body, "a preprocessor directive stands among its groups");
            refused = true;
            return std::nullopt;
        }

        moved_ += static_cast<unsigned>(std::ranges::distance(
            std::views::zip(units, sorted) |
            std::views::filter([&](const auto& pair) { return !same_place(std::get<0>(pair), std::get<1>(pair)); })));
        // Each unit without the blank lines that ended it, one blank line
        // between two, and after the last whatever ended the run.
        const std::string_view run  = source_.substr(area_begin, run_end - area_begin);
        const std::string_view tail = run.substr(run.find_last_not_of(kBlank) + 1);
        const std::string ordered = std::ranges::fold_left(sorted, std::string(), [&](std::string out, const Unit& u) {
            return std::move(out) + (out.empty() ? "" : "\n\n") +
                   without_trailing_blank(edited(source_, u.begin, u.end, nested));
        });
        return Edit{area_begin, run_end, ordered + std::string(tail)};
    }

    void refuse(const ClassBody& body, std::string_view reason) {
        refusals_.push_back({body.line, std::format("the groups of `{}` are left as written: {}", body.name, reason)});
    }

    std::string_view     source_;
    std::vector<Refusal> refusals_;
    unsigned             moved_ = 0;
};

// ----- the half that reaches Clang ------------------------------------------

class Bodies {
  public:
    explicit Bodies(const clang::SourceManager& sm) : sm_(sm) {}

    std::vector<ClassBody> in(const clang::DeclContext* scope) const {
        std::vector<ClassBody> out;
        // substrate generic algorithm: tree walk: collects the classes of the scope, and of the namespaces in it.
        std::ranges::for_each(scope->decls(), [&](const clang::Decl* decl) {
            if (decl->isImplicit() || sm_.getFileID(sm_.getFileLoc(decl->getLocation())) != sm_.getMainFileID())
                return;
            if (const auto* ns = llvm::dyn_cast<clang::NamespaceDecl>(decl)) {
                std::ranges::copy(in(ns), std::back_inserter(out));
                return;
            }
            if (const auto* linkage = llvm::dyn_cast<clang::LinkageSpecDecl>(decl)) {
                std::ranges::copy(in(linkage), std::back_inserter(out));
                return;
            }
            const clang::CXXRecordDecl* record = llvm::dyn_cast<clang::CXXRecordDecl>(decl);
            if (const auto* tmpl = llvm::dyn_cast<clang::ClassTemplateDecl>(decl))
                record = tmpl->getTemplatedDecl();
            if (record == nullptr || record->isInjectedClassName() || !record->isThisDeclarationADefinition())
                return;
            out.push_back(body_of(record));
        });
        return out;
    }

  private:
    unsigned offset(clang::SourceLocation loc) const { return sm_.getFileOffset(sm_.getFileLoc(loc)); }

    ClassBody body_of(const clang::CXXRecordDecl* record) const {
        ClassBody body;
        body.name  = record->getNameAsString();
        body.line  = sm_.getLineNumber(sm_.getMainFileID(), offset(record->getLocation()));
        body.begin = offset(record->getBraceRange().getBegin()) + 1;
        body.end   = offset(record->getBraceRange().getEnd());
        std::ranges::copy(record->fields() | std::views::transform(
                                                 [&](const clang::FieldDecl* f) { return offset(f->getBeginLoc()); }),
                          std::back_inserter(body.fields));
        // The member functions as written: a template by its head, a friend
        // by its `friend`.
        // substrate generic algorithm: effect walk: notes each member function of the class.
        std::ranges::for_each(record->decls(), [&](const clang::Decl* member) {
            const clang::Decl* declared = member;
            if (const auto* befriended = llvm::dyn_cast<clang::FriendDecl>(member))
                declared = befriended->getFriendDecl();
            if (declared == nullptr || member->isImplicit() ||
                !(llvm::isa<clang::FunctionDecl>(declared) || llvm::isa<clang::FunctionTemplateDecl>(declared)))
                return;
            body.functions.push_back(offset(member->getBeginLoc()));
            body.function_ends.push_back(offset(member->getEndLoc()));
        });
        body.nested = in(record);
        return body;
    }

    const clang::SourceManager& sm_;
};

} // namespace

std::vector<ClassBody> class_bodies(clang::ASTUnit& ast) {
    return Bodies(ast.getSourceManager()).in(ast.getASTContext().getTranslationUnitDecl());
}

Rewrite order_groups(std::string_view source, const std::vector<ClassBody>& classes) {
    Orderer           orderer(source);
    std::vector<Edit> edits = classes |
                              std::views::transform([&](const ClassBody& body) { return orderer.order(body); }) |
                              std::views::join | std::ranges::to<std::vector>();
    std::ranges::sort(edits, {}, &Edit::begin);
    const unsigned moved = orderer.moved();
    return Rewrite{std::move(edits), std::move(orderer).refusals(), moved};
}

} // namespace beman::specgen::split_inline
