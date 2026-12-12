// tools/tidy/specgen_tidy_module.cpp                               -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// The specgen clang-tidy module (docs/plans/no-raw-loops-tidy-plugin.md),
// loaded into the *pinned* LLVM's own clang-tidy via --load (decision
// llvm-toolchain-pin: the pin covers clang-tidy and any plugin built against
// it). The static registrar below runs at dlopen time and appends this
// module to the same llvm::Registry the built-in modules use — which is why
// this library must never link against libclangTidy.a: that would hand it a
// private copy of the registry, and the checks would register where nobody
// reads. Its only link inputs are its own objects; every undefined symbol
// resolves at load time against the clang-tidy binary that dlopens it.
//
// ClangTidyModuleRegistry is declared in ClangTidyModule.h; the separate
// ClangTidyModuleRegistry.h spelling is deprecated in LLVM 22 and removed in
// 24, so only ClangTidyModule.h and ClangTidyCheck.h are included.

#include "clang-tidy/ClangTidyCheck.h"
#include "clang-tidy/ClangTidyModule.h"

#include <clang/AST/Stmt.h>
#include <clang/ASTMatchers/ASTMatchFinder.h>
#include <clang/ASTMatchers/ASTMatchers.h>
#include <clang/Basic/SourceLocation.h>

#include <llvm/ADT/StringRef.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <optional>

namespace beman::specgen::tidy {

namespace {

// The exact marker docs/CODING_RULES.md ("No raw loops") prescribes, matched
// as literal text the way tools/check-raw-loops.cmake matches it — which
// keeps that gate's one recorded limit, a marker inside a string literal
// counting as a mark, rather than trading it for a different rule.
constexpr llvm::StringRef kMarker = "substrate generic algorithm";

// The no-raw-switch check's marker, read the same way.
constexpr llvm::StringRef kSwitchMarker = "enumeration eliminator";

// A line whose first non-blank characters open or continue a comment: `//`,
// `/*`, or a block comment's continuation `*`. The same three prefixes the
// text gate's upward walk accepts.
bool is_comment_line(llvm::StringRef line) {
    const llvm::StringRef trimmed = line.ltrim(" \t");
    return trimmed.starts_with("//") || trimmed.starts_with("/*") || trimmed.starts_with("*");
}

// The line that carries `marker` for `site`: its own line (the
// trailing-comment form), or one in the contiguous run of comment lines
// directly above it (the block form). Shared by every check whose escape
// hatch is a marker comment, so the doctrines agree on what "marked" means.
// An unreadable buffer is reported as marked by an empty line, since there is
// nothing to read and so nothing to report.
std::optional<llvm::StringRef>
marker_line(const clang::SourceManager& sm, clang::SourceLocation site, llvm::StringRef marker) {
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

// The kinds a loop marker's reason opens with (docs/CODING_RULES.md, "No raw
// loops"). `implements` takes the name of what the loop implements.
constexpr std::array<llvm::StringRef, 6> kLoopKinds = {
    "implements", "scatter", "effect walk", "tree walk", "cursor scan", "awaiting rewrite"};

// Whether the text after the marker on `line` opens with a kind: `: `, then
// the kind, ending at a word boundary; `implements` must name something. An
// empty line is an unreadable buffer and passes.
bool reason_has_kind(llvm::StringRef line, llvm::StringRef marker) {
    if (line.empty())
        return true;
    llvm::StringRef reason = line.substr(line.find(marker) + marker.size());
    if (!reason.consume_front(": "))
        return false;
    return std::ranges::any_of(kLoopKinds, [&](llvm::StringRef kind) {
        if (!reason.starts_with(kind))
            return false;
        const llvm::StringRef rest = reason.substr(kind.size());
        if (kind == "implements")
            return rest.size() > 1 && rest.front() == ' ' && std::isalnum(static_cast<unsigned char>(rest[1])) != 0;
        return rest.empty() || std::isalnum(static_cast<unsigned char>(rest.front())) == 0;
    });
}

} // namespace

// The no-raw-loops check (docs/CODING_RULES.md "No raw loops"): every `for`,
// range-`for`, `while`, and `do` outside a substrate generic algorithm is a
// defect unless it carries the marker on the loop line (trailing-comment
// form) or in the contiguous run of comment lines directly above it (block
// form), and the marker's reason opens with the kind of loop it is. The AST
// supplies the loop sites — one per template, at the macro
// *use* for a loop a macro produces — and the raw source buffer supplies the
// marker rule, read exactly as tools/check-raw-loops.cmake reads it, so the
// doctrine and the marked sites do not change with the mechanism.
class NoRawLoopsCheck : public clang::tidy::ClangTidyCheck {
  public:
    using clang::tidy::ClangTidyCheck::ClangTidyCheck;

    void registerMatchers(clang::ast_matchers::MatchFinder* finder) override {
        using namespace clang::ast_matchers;
        // One site per loop as written: a loop in a template body is
        // matched in the template, not once per instantiation.
        finder->addMatcher(forStmt(unless(isInTemplateInstantiation())).bind("loop"), this);
        finder->addMatcher(cxxForRangeStmt(unless(isInTemplateInstantiation())).bind("loop"), this);
        finder->addMatcher(whileStmt(unless(isInTemplateInstantiation())).bind("loop"), this);
        finder->addMatcher(doStmt(unless(isInTemplateInstantiation())).bind("loop"), this);
    }

    void check(const clang::ast_matchers::MatchFinder::MatchResult& result) override {
        const auto* loop = result.Nodes.getNodeAs<clang::Stmt>("loop");
        if (loop == nullptr)
            return;
        const clang::SourceManager& sm = *result.SourceManager;
        // The expansion location: a loop produced by a macro is a site at
        // the macro's use, which the text gate could not see at all.
        const clang::SourceLocation site = sm.getExpansionLoc(loop->getBeginLoc());
        if (site.isInvalid())
            return;
        const std::optional<llvm::StringRef> line = marker_line(sm, site, kMarker);
        if (!line) {
            diag(site,
                 "raw loop outside a substrate generic algorithm; convert it to a named algorithm, or mark it "
                 "'// substrate generic algorithm: <kind> <reason>' on the loop line or in the comment block "
                 "directly above it");
            return;
        }
        if (!reason_has_kind(*line, kMarker))
            diag(site,
                 "the marker's reason does not open with its kind; write '// substrate generic algorithm: "
                 "<kind> <reason>', the kind one of 'implements <name>', 'scatter', 'effect walk', "
                 "'tree walk', 'cursor scan' or 'awaiting rewrite'");
    }
};

// The no-raw-switch check (docs/CODING_RULES.md "No raw switch over an
// enumeration"): a `switch` whose condition has enumeration type is a defect
// unless it carries the marker. An enumeration is a sum type, and
// foundation/enumeration.hpp (`table`, `match`) is its eliminator: a case
// missing from either fails to compile, where `-Wswitch` is a warning that a
// fallback `return` or a `default:` silences. A `switch` over a `char` or an
// `int` is not an enumeration's and is outside the rule by construction.
class NoRawSwitchCheck : public clang::tidy::ClangTidyCheck {
  public:
    using clang::tidy::ClangTidyCheck::ClangTidyCheck;

    void registerMatchers(clang::ast_matchers::MatchFinder* finder) override {
        using namespace clang::ast_matchers;
        finder->addMatcher(
            switchStmt(unless(isInTemplateInstantiation()),
                       // An unscoped enumeration is promoted to int in the condition.
                       hasCondition(ignoringImpCasts(expr(hasType(hasUnqualifiedDesugaredType(enumType()))))))
                .bind("switch"),
            this);
    }

    void check(const clang::ast_matchers::MatchFinder::MatchResult& result) override {
        const auto* statement = result.Nodes.getNodeAs<clang::SwitchStmt>("switch");
        if (statement == nullptr)
            return;
        const clang::SourceManager& sm   = *result.SourceManager;
        const clang::SourceLocation site = sm.getExpansionLoc(statement->getBeginLoc());
        if (site.isInvalid() || marker_line(sm, site, kSwitchMarker))
            return;
        diag(site,
             "switch over an enumeration; use foundation::table or foundation::match so that a missing "
             "enumerator is a compile error, or mark it '// enumeration eliminator: <reason>' on the switch line "
             "or in the comment block directly above it");
    }
};

class SpecgenModule : public clang::tidy::ClangTidyModule {
  public:
    void addCheckFactories(clang::tidy::ClangTidyCheckFactories& factories) override {
        factories.registerCheck<NoRawLoopsCheck>("specgen-no-raw-loops");
        factories.registerCheck<NoRawSwitchCheck>("specgen-no-raw-switch");
    }
};

// The registrar object whose constructor performs the registration at
// dlopen time.
static clang::tidy::ClangTidyModuleRegistry::Add<SpecgenModule>
    specgen_module_registration("specgen-module", "beman.specgen house checks");

} // namespace beman::specgen::tidy
