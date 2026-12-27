// src/beman/specgen/split_inline/definition_order.cpp             -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/split_inline/definition_order.hpp>

#include <beman/specgen/split_inline/edits.hpp>
#include <beman/specgen/split_inline/rewrite.hpp>

#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
#include <clang/AST/DeclBase.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/Basic/SourceLocation.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Frontend/ASTUnit.h>
#include <llvm/Support/Casting.h>

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace beman::specgen::split_inline {

namespace {

constexpr std::string_view kBlank = " \t\r\n";

bool blank(std::string_view text) { return text.find_first_not_of(kBlank) == std::string_view::npos; }

unsigned line_start(std::string_view source, unsigned at) {
    const std::size_t nl = source.substr(0, at).rfind('\n');
    return nl == std::string_view::npos ? 0 : static_cast<unsigned>(nl + 1);
}

unsigned next_line_start(std::string_view source, unsigned at) {
    const std::size_t nl = source.find('\n', at);
    return nl == std::string_view::npos ? static_cast<unsigned>(source.size()) : static_cast<unsigned>(nl + 1);
}

// Whether the line starting at `at` is a comment that belongs to the
// definition under it: a line comment that is not a section header.
bool travels(std::string_view source, unsigned at) {
    const std::string_view line  = source.substr(at, next_line_start(source, at) - at);
    const std::size_t      first = line.find_first_not_of(kBlank);
    if (first == std::string_view::npos || !line.substr(first).starts_with("//"))
        return false;
    return line.find("\\rSec") == std::string_view::npos;
}

// The start of the block a definition moves as: its own first line, and the
// comment lines directly above it.
unsigned block_begin(std::string_view source, unsigned begin) {
    const unsigned own = line_start(source, begin);
    if (own == 0 || !travels(source, line_start(source, own - 1)))
        return own;
    return block_begin(source, own - 1);
}

// A definition as the text that moves.
struct Block {
    unsigned begin      = 0;
    unsigned end        = 0;
    unsigned declared   = 0;
    bool     documented = false; // a docblock is among the comment lines above it
    bool     bare       = false; // no comment line is above it
};

// Whether the comment lines of a block hold a docblock.
bool has_docblock(std::string_view comments) {
    return std::ranges::any_of(comments | std::views::split('\n'), [](auto&& part) {
        const std::string_view line(part.begin(), part.end());
        const std::size_t      first = line.find_first_not_of(kBlank);
        return first != std::string_view::npos &&
               (line.substr(first).starts_with("//!") || line.substr(first).starts_with("/*!"));
    });
}

} // namespace

Span definition_block(std::string_view source, const MemberDefinition& definition) {
    return {block_begin(source, definition.begin),
            next_line_start(source, definition.end == 0 ? 0 : definition.end - 1)};
}

Rewrite order_definitions(std::string_view source, const std::vector<MemberDefinition>& definitions) {
    std::vector<Block> blocks;
    std::ranges::transform(definitions, std::back_inserter(blocks), [&](const MemberDefinition& d) {
        const Span block = definition_block(source, d);
        return Block{block.begin,
                     block.end,
                     d.declared,
                     has_docblock(source.substr(block.begin, line_start(source, d.begin) - block.begin)),
                     block.begin == line_start(source, d.begin)};
    });
    std::ranges::sort(blocks, {}, &Block::begin);

    // The runs: neighbours with nothing but blank lines between them.
    const auto run_on = [&](const Block& a, const Block& b) {
        return a.end <= b.begin && blank(source.substr(a.end, b.begin - a.end));
    };
    Rewrite plan;
    std::ranges::for_each(blocks | std::views::chunk_by(run_on), [&](auto&& run) {
        // A definition with nothing written above it is of the item above
        // it, when that has a docblock: the two are one item to `generate`,
        // and move as one, by where the first is declared.
        std::vector<std::vector<Block>> ordered;
        std::ranges::for_each(run, [&](const Block& block) {
            if (!ordered.empty() && block.bare && ordered.back().front().documented)
                ordered.back().push_back(block);
            else
                ordered.push_back({block});
        });
        std::ranges::stable_sort(ordered, {}, [](const std::vector<Block>& unit) { return unit.front().declared; });
        const std::vector<Block> sorted     = ordered | std::views::join | std::ranges::to<std::vector>();
        const auto               same_place = [](const Block& a, const Block& b) { return a.begin == b.begin; };
        if (std::ranges::equal(run, sorted, same_place))
            return;
        plan.moved += static_cast<unsigned>(std::ranges::count_if(std::views::zip(run, sorted), [&](const auto& pair) {
            return !same_place(std::get<0>(pair), std::get<1>(pair));
        }));
        // Each definition without the blank lines after it, one blank line
        // between two, and the last ending as the run's last did.
        const unsigned         begin = run.front().begin;
        const unsigned         end   = run.back().end;
        const std::string_view whole = source.substr(begin, end - begin);
        const std::string_view tail  = whole.substr(whole.find_last_not_of(kBlank) + 1);
        std::string text = std::ranges::fold_left(sorted, std::string(), [&](std::string out, const Block& b) {
            const std::string_view block = source.substr(b.begin, b.end - b.begin);
            return std::move(out) + (out.empty() ? "" : "\n\n") +
                   std::string(block.substr(0, block.find_last_not_of(kBlank) + 1));
        });
        plan.edits.push_back({begin, end, std::move(text) + std::string(tail)});
    });
    return plan;
}

namespace {

// ----- the half that reaches Clang ------------------------------------------

class Definitions {
  public:
    explicit Definitions(const clang::SourceManager& sm) : sm_(sm) {}

    void in(const clang::DeclContext* scope, std::vector<MemberDefinition>& out) const {
        // substrate generic algorithm: tree walk: visits each declaration of the scope, and of the namespaces in it.
        std::ranges::for_each(scope->decls(), [&](const clang::Decl* decl) {
            if (decl->isImplicit() || sm_.getFileID(sm_.getFileLoc(decl->getLocation())) != sm_.getMainFileID())
                return;
            if (const auto* ns = llvm::dyn_cast<clang::NamespaceDecl>(decl)) {
                in(ns, out);
                return;
            }
            if (const auto* linkage = llvm::dyn_cast<clang::LinkageSpecDecl>(decl)) {
                in(linkage, out);
                return;
            }
            const auto*                tmpl = llvm::dyn_cast<clang::FunctionTemplateDecl>(decl);
            const clang::FunctionDecl* fn =
                tmpl != nullptr ? tmpl->getTemplatedDecl() : llvm::dyn_cast<clang::FunctionDecl>(decl);
            if (fn == nullptr || !llvm::isa<clang::CXXMethodDecl>(fn) || !fn->isOutOfLine() ||
                !fn->isThisDeclarationADefinition())
                return;
            const clang::FunctionDecl*  first = fn->getFirstDecl();
            const clang::SourceLocation begin = fn->getOuterLocStart();
            const clang::SourceLocation end   = decl->getEndLoc();
            // A definition a macro wrote, or one with no declaration in this
            // file's class, is not one this pass can place.
            if (first == fn || begin.isMacroID() || end.isMacroID() || first->getLocation().isMacroID() ||
                sm_.getFileID(first->getLocation()) != sm_.getMainFileID())
                return;
            const unsigned own =
                tmpl != nullptr ? std::min(offset(tmpl->getBeginLoc()), offset(begin)) : offset(begin);
            out.push_back({own, offset(end) + 1, offset(first->getLocation())});
        });
    }

  private:
    unsigned offset(clang::SourceLocation loc) const { return sm_.getFileOffset(sm_.getFileLoc(loc)); }

    const clang::SourceManager& sm_;
};

} // namespace

std::vector<MemberDefinition> member_definitions(clang::ASTUnit& ast) {
    std::vector<MemberDefinition> out;
    Definitions(ast.getSourceManager()).in(ast.getASTContext().getTranslationUnitDecl(), out);
    return out;
}

} // namespace beman::specgen::split_inline
