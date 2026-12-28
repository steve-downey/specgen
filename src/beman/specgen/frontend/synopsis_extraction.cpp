// src/beman/specgen/frontend/synopsis_extraction.cpp             -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/frontend/synopsis_extraction.hpp>

#include <beman/specgen/frontend/declaration_trace.hpp>
#include <beman/specgen/foundation/identifier.hpp>
#include <beman/specgen/frontend/code_context.hpp>
#include <beman/specgen/frontend/decl_projections.hpp>
#include <beman/specgen/frontend/declaration_masks.hpp>
#include <beman/specgen/frontend/docblock_lookup.hpp>
#include <beman/specgen/frontend/directive_sets.hpp>
#include <beman/specgen/frontend/draft_format.hpp>
#include <beman/specgen/frontend/expos_spellings.hpp>
#include <beman/specgen/frontend/file_views.hpp>
#include <beman/specgen/frontend/macro_spellings.hpp>
#include <beman/specgen/frontend/merged_twins.hpp>
#include <beman/specgen/frontend/qualifiers.hpp>
#include <beman/specgen/frontend/record_members.hpp>
#include <beman/specgen/frontend/requires_clauses.hpp>
#include <beman/specgen/ir.hpp>
#include <beman/specgen/section_markers.hpp>
#include <beman/specgen/span_sentinels.hpp>
#include <beman/specgen/synopsis_edits.hpp>

#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
#include <clang/AST/DeclBase.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/Stmt.h>
#include <clang/AST/RawCommentList.h>
#include <clang/AST/TypeBase.h>
#include <clang/AST/TypeLoc.h>
#include <clang/Basic/SourceLocation.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Basic/Specifiers.h>
#include <clang/Basic/TokenKinds.h>
#include <clang/Lex/Lexer.h>
#include <clang/Lex/Token.h>
#include <llvm/ADT/StringRef.h>
#include <llvm/Support/Casting.h>

#include <algorithm>
#include <cstddef>
#include <format>
#include <iterator>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace beman::specgen::frontend {

using grammar::parse_ref;
using span_sentinels::span_sentinel;
using span_sentinels::SpanInfo;
using synopsis_edits::add_dominant_edit;
using synopsis_edits::sort_back_to_front;
using synopsis_edits::SynopsisEdit;

namespace {

// Blank lines left directly before a class's closing brace -- by a member
// removed from the end of the body -- are dropped before formatting.
// clang-format drops them itself unless the closing `};` carries a trailing
// comment, which an exposition-only class's `// exposition only` is, so
// without this the marked class kept a blank line its unmarked twin does not.
std::string drop_blank_lines_before_close(std::string text) {
    const std::size_t close = text.rfind('}');
    if (close == std::string::npos)
        return text;
    const std::size_t content = text.find_last_not_of(" \t\n", close == 0 ? 0 : close - 1);
    if (content == std::string::npos)
        return text;
    const std::size_t first_newline = text.find('\n', content);
    const std::size_t last_newline  = text.rfind('\n', close);
    if (first_newline == std::string::npos || first_newline >= last_newline)
        return text;
    text.erase(first_newline, last_newline - first_newline);
    return text;
}

// The first offset of the run of cv-qualifier keywords written immediately
// before `begin`, or `begin` itself; never earlier than `floor`. A
// QualifiedTypeLoc begins at its unqualified child on this Clang -- the same
// quirk alias_rhs_source_range works around -- so the `const` in
// `const T& obj` sits outside the declared type's TypeLoc and would survive a
// mask taken from it (issue #33).
unsigned cv_run_begin(llvm::StringRef buffer, unsigned begin, unsigned floor) {
    static constexpr std::string_view qualifiers[] = {"const", "volatile"};
    // substrate generic algorithm: cursor scan: a backwards walk over a run of tokens
    // whose length is not known in advance, each step's start being the next
    // step's end -- no adaptor over the buffer says that.
    for (;;) {
        const std::size_t last = buffer.substr(0, begin).find_last_not_of(" \t\n\v\f\r");
        if (last == llvm::StringRef::npos)
            return begin;
        const auto written = [&](std::string_view keyword) {
            if (last + 1 < floor + keyword.size())
                return false;
            const std::size_t start = last + 1 - keyword.size();
            return std::string_view(buffer.substr(start, keyword.size())) == keyword &&
                   (start == 0 || !foundation::is_identifier_char(buffer[start - 1]));
        };
        const auto* const found = std::ranges::find_if(qualifiers, written);
        if (found == std::ranges::end(qualifiers))
            return begin;
        begin = static_cast<unsigned>(last + 1 - found->size());
    }
}

// Replace an initializer as one dominant edit, including a copy-init's `=`.
// Masks dominate qualifier and exposition edits inside implementation text.
void add_initializer_edit(std::vector<SynopsisEdit>& edits,
                          const clang::VarDecl*      variable,
                          llvm::StringRef            buffer,
                          unsigned                   decl_begin,
                          const Source&              src,
                          std::string                replacement = {});

void add_initializer_edit(std::vector<SynopsisEdit>& edits,
                          const clang::VarDecl*      variable,
                          llvm::StringRef            buffer,
                          unsigned                   decl_begin,
                          const Source&              src,
                          std::string                replacement) {
    const clang::Expr* init = variable->getInit();
    if (init == nullptr || !init->getSourceRange().isValid())
        return;
    unsigned          init_begin = src.offset(init->getSourceRange().getBegin());
    const unsigned    init_end   = src.token_end(init->getSourceRange().getEnd());
    const std::size_t equal      = llvm::StringRef(buffer.data(), init_begin).find_last_not_of(" \t\n\v\f\r");
    if (equal != llvm::StringRef::npos && buffer[equal] == '=')
        init_begin = static_cast<unsigned>(equal);
    if (init_begin >= decl_begin && init_end > init_begin)
        add_dominant_edit(edits, SynopsisEdit{init_begin, init_end, std::move(replacement)});
}

// What extract_synopsis builds for one class: the walk's state as members,
// and each of the walk's rules as a member function (issue #447). It used to
// be one function of some eight hundred lines, its state about twenty locals
// that a dozen lambdas captured by reference.
class ClassSynopsis {
  public:
    ClassSynopsis(const clang::CXXRecordDecl* record,
                  const CodeContext&          cc,
                  const SynopsisRules&        rules,
                  const clang::Decl*          head_decl)
        : record_(record),
          cc_(cc),
          rules_(rules),
          head_decl_(head_decl),
          head_(head_decl != nullptr ? head_decl : record),
          buffer_(file_buffer(cc.sm, cc.sm.getFileLoc(head_->getBeginLoc()))),
          class_begin_(cc.file_offset(head_->getBeginLoc())),
          class_end_(cc.token_end(record->getEndLoc())),
          expos_self_(cc.expos_set.find(head_->getCanonicalDecl())),
          comments_(file_comments(record->getASTContext(), cc.sm, cc.sm.getFileLoc(record->getBeginLoc()))) {}

    beman::specgen::ir::CodeText extract();

  private:
    // A class-scope `\ref` line, and whether the run of declarations it
    // labels contributes anything to the synopsis.
    struct RefGroup {
        unsigned begin = 0;
        unsigned end   = 0;
        bool     live  = false;
    };

    // Access-specifier labels (design §6): a `private:`/`protected:` label
    // whose whole section is omitted is itself removed, so the synopsis
    // carries no empty exposition section. Tracked during the member walk,
    // resolved after it. `anything_before` records whether any member had
    // rendered when the label was reached: in a struct or union, a `public:`
    // label with nothing rendered before it says nothing once the preceding
    // private section is elided -- default member access is already public --
    // and used to survive as a stray leading label (issue #7).
    struct AccessLabel {
        const clang::Decl*     decl;
        clang::AccessSpecifier access;
        bool                   survivor        = false;
        bool                   anything_before = false;
    };

    bool expos_class() const { return expos_self_ != cc_.expos_set.end(); }

    void     name_the_class();
    void     add_library_index(const clang::NamedDecl* named, std::string parent);
    void     add_exposid(const clang::NamedDecl* member_decl, const std::string& name);
    unsigned line_start(unsigned pos) const;
    unsigned past_newline(unsigned at) const;
    bool     inside_direct_declaration(unsigned pos) const;
    void     collect_ref_groups();
    void     omit_line(const clang::Decl* outer);
    void     omit_empty_declarations();
    void     finish_group();
    void     open_groups_before(unsigned offset);
    void     mark_survivor();
    void     nested_function_edits(const clang::CXXRecordDecl* nested);
    void     walk_member(const clang::Decl* member);
    bool     anonymous_aggregate(const clang::Decl* member);
    bool     exposition_nested_class(const clang::Decl*          member,
                                     const clang::CXXRecordDecl* nested_record,
                                     const clang::Decl*          expos_key);
    bool     exposition_static_member(const clang::Decl* member);
    void     member_alias(const clang::TypeAliasDecl* alias);
    void     member_function(const clang::Decl* member, const clang::FunctionDecl* fn);
    void     drop_orphaned_labels();
    bool     inside_removed(unsigned begin, unsigned end) const;
    void     respell_names();
    void     plain_comment_edit(unsigned raw_begin, llvm::StringRef raw, std::size_t begin, std::size_t end);
    void     strip_comments();

    const clang::CXXRecordDecl* record_;
    const CodeContext&          cc_;
    const SynopsisRules&        rules_;
    // The ClassTemplateDecl of a class template, whose `template` keyword
    // starts the extraction; null for an ordinary class.
    const clang::Decl* head_decl_;
    const clang::Decl* head_;
    llvm::StringRef    buffer_;
    unsigned           class_begin_;
    unsigned           class_end_;
    // An exposition-only class is not a library entity, so neither it nor its
    // members take an index entry; it is named by its exposid.
    std::map<const clang::Decl*, std::string>::const_iterator expos_self_;
    const std::map<unsigned, clang::RawComment*>*             comments_;

    ExtractionEdits           out_;
    std::vector<SynopsisEdit> seebelow_edits_;
    // Every span the synopsis will not contain: the whole-member removals
    // omit_line makes and the spliced-away in-class bodies and replaced
    // ranges the member walk makes. The qualifier/expos/comment edit sources
    // all filter against it -- an edit nested inside a removal must never be
    // emitted, because the descending-offset apply applies the inner
    // (further-right) edit first and its watermark then skips the *removal*.
    // That inversion is exactly how a body naming a droppable qualifier used
    // to survive into the synopsis while its unqualified twin was spliced to
    // `;` (issue #5).
    std::vector<std::pair<unsigned, unsigned>> removed_ranges_;
    std::vector<RefGroup>                      ref_groups_;
    std::vector<AccessLabel>                   labels_;
    bool                                       member_shown_  = false; // any member rendered so far
    long                                       current_label_ = -1;
    std::optional<std::size_t>                 current_group_;
    std::size_t                                next_group_ = 0;
};

// Declarations that have no separate wording item carry their library index
// in the synopsis spelling itself. The class name is a global facility;
// eligible member names carry the enclosing class as the span payload and
// render as \libmember. Use source locations before formatting, like every
// other semantic synopsis rewrite.
void ClassSynopsis::add_library_index(const clang::NamedDecl* named, std::string parent) {
    if (expos_class())
        return;
    if (named == nullptr || named->getName().empty() || named->getLocation().isInvalid())
        return;
    const unsigned begin = cc_.offset(named->getLocation());
    const unsigned end   = cc_.token_end(named->getLocation());
    if (begin < class_begin_ || end > class_end_ || end <= begin)
        return;
    const std::string sentinel = out_.sentinel(
        SpanInfo{beman::specgen::ir::SpanKind::LibraryIndex, named->getNameAsString(), std::move(parent)});
    out_.edits.push_back(SynopsisEdit{begin, end, sentinel});
}

// Rewrite `member_decl`'s declared name to an `\exposid` sentinel and append a
// `// exposition only` comment after its `;`. Used for exposition-only data
// members (and, later, expos helper functions).
void ClassSynopsis::add_exposid(const clang::NamedDecl* member_decl, const std::string& name) {
    const std::string sentinel   = out_.sentinel(SpanInfo{beman::specgen::ir::SpanKind::ExposId, name, name});
    const unsigned    name_begin = cc_.offset(member_decl->getLocation());
    const unsigned    name_end   = cc_.token_end(member_decl->getLocation());
    out_.edits.push_back(SynopsisEdit{name_begin, name_end, sentinel});
    unsigned semi_end = cc_.token_end(member_decl->getEndLoc());
    if (const std::optional<clang::Token> semi =
            clang::Lexer::findNextToken(member_decl->getEndLoc(), cc_.sm, cc_.lang_opts);
        semi && semi->is(clang::tok::semi))
        semi_end = cc_.offset(semi->getLocation()) + 1;
    out_.edits.push_back(SynopsisEdit{semi_end, semi_end, " // exposition only"});
}

// An exposition-only class is named by its exposid; an ordinary one carries
// its library index. The marker is keyed on the declaration the class arm
// extracts from: the ClassTemplateDecl for a primary template, the record
// itself for a specialization. The `// exposition only` tail goes in before
// formatting, so clang-format wraps the line it ends.
void ClassSynopsis::name_the_class() {
    if (!expos_class()) {
        add_library_index(record_, {});
        return;
    }
    const auto*       named = llvm::cast<clang::NamedDecl>(head_);
    const std::string sentinel =
        out_.sentinel(SpanInfo{beman::specgen::ir::SpanKind::ExposId, expos_self_->second, expos_self_->second});
    const unsigned name_begin = cc_.offset(named->getLocation());
    const unsigned name_end   = cc_.token_end(named->getLocation());
    out_.edits.push_back(SynopsisEdit{name_begin, name_end, sentinel});
    unsigned tail = cc_.token_end(record_->getEndLoc());
    if (const std::optional<clang::Token> semi =
            clang::Lexer::findNextToken(record_->getEndLoc(), cc_.sm, cc_.lang_opts);
        semi && semi->is(clang::tok::semi))
        tail = cc_.offset(semi->getLocation()) + 1;
    out_.edits.push_back(SynopsisEdit{tail, tail, " // exposition only"});
}

// Start of the physical line containing `pos`, never earlier than
// `class_begin_` -- the reverse scan omit_line and the docblock-removal pass
// both need, written once with rfind rather than as two hand-rolled
// decrementing whiles doing the same search.
unsigned ClassSynopsis::line_start(unsigned pos) const {
    // `pos - class_begin_` is unsigned: a `pos` before the class would wrap
    // to a huge length and search the whole rest of the buffer, returning a
    // line start *after* `pos`. Every call site is filtered to
    // `>= class_begin_`, so this is unreachable today -- but the two
    // decrementing loops this replaced could not underflow at all, and the
    // guard is what keeps that true of the replacement.
    if (pos <= class_begin_)
        return class_begin_;
    const std::size_t nl = buffer_.substr(class_begin_, pos - class_begin_).rfind('\n');
    return nl == llvm::StringRef::npos ? class_begin_ : static_cast<unsigned>(class_begin_ + nl + 1);
}

// `at`, moved past the line ending that starts there, if any, within the
// class: a removal that takes a whole line takes its newline too, so it
// leaves no blank gap.
unsigned ClassSynopsis::past_newline(unsigned at) const {
    if (at < class_end_ && buffer_[at] == '\r')
        ++at;
    if (at < class_end_ && buffer_[at] == '\n')
        ++at;
    return at;
}

bool ClassSynopsis::inside_direct_declaration(unsigned pos) const {
    return std::ranges::any_of(record_->decls(), [&](const clang::Decl* member) {
        if (member->isImplicit() || member->getBeginLoc().isInvalid() || member->getEndLoc().isInvalid())
            return false;
        const unsigned begin = cc_.file_offset(member->getBeginLoc());
        const unsigned end   = cc_.token_end(member->getEndLoc());
        return begin < pos && pos < end;
    });
}

// A class-scope `\ref` line labels the declarations up to the next such
// line. Keep the line only if that run contributes something to the
// synopsis. Collect the physical lines before walking members because Clang
// can merge the header and a following `//! \merge` into one raw comment.
// Comments lexically inside a direct declaration (a nested class or an
// in-class function body) belong to that declaration, not this class's
// groups, and remain untouched here.
void ClassSynopsis::collect_ref_groups() {
    if (comments_ == nullptr)
        return;
    // substrate generic algorithm: cursor scan: the outer traversal is a filtered fold
    // over Clang's ordered raw-comment map into ref_groups_; the inner
    // traversal is a stateful physical-line scan because StringRef has no
    // line view that preserves byte offsets and the missing-final-newline
    // boundary needed for exact source edits.
    for (const auto& [offset, comment] : *comments_ | std::views::filter([&](const auto& entry) {
             return entry.first >= class_begin_ && entry.first < class_end_;
         })) {
        const llvm::StringRef raw           = comment->getRawText(cc_.sm);
        const unsigned        comment_begin = cc_.file_offset(comment->getBeginLoc());
        // substrate generic algorithm: cursor scan: a stateful physical-line scan over
        // StringRef preserves each line's source offset and handles a final
        // line without a newline, which no available line view provides.
        for (std::size_t begin = 0; begin < raw.size();) {
            const std::size_t     newline  = raw.find('\n', begin);
            const std::size_t     end      = newline == llvm::StringRef::npos ? raw.size() : newline;
            const llvm::StringRef line     = raw.slice(begin, end);
            const unsigned        absolute = comment_begin + static_cast<unsigned>(begin);
            if (!inside_direct_declaration(absolute) &&
                line_vocabulary(line.ltrim(" \t")) == CommentVocabulary::Draft &&
                parse_ref(std::string_view(line.data(), line.size()))) {
                unsigned absolute_end = comment_begin + static_cast<unsigned>(end);
                if (newline != llvm::StringRef::npos)
                    ++absolute_end;
                else
                    absolute_end = past_newline(absolute_end);
                ref_groups_.push_back(RefGroup{line_start(absolute), absolute_end});
            }
            if (newline == llvm::StringRef::npos)
                break;
            begin = newline + 1;
        }
    }
}

// Remove a member's whole physical line(s): from the start of its line (so
// its indentation goes too) through the trailing `;` and the newline after
// it, leaving no blank gap. `outer` is the decl whose text is removed -- the
// FriendDecl for a hidden friend, so `friend` is included.
void ClassSynopsis::omit_line(const clang::Decl* outer) {
    const unsigned remove_begin = line_start(cc_.file_offset(outer->getBeginLoc()));
    const unsigned remove_end   = past_newline(member_declaration_end(outer, cc_));
    out_.edits.push_back(SynopsisEdit{remove_begin, remove_end, ""});
    removed_ranges_.emplace_back(remove_begin, remove_end);
}

// An empty member-declaration, a `;` where no member is, gets no declaration
// from Clang, so no member edit removes it and the class's own text kept it
// as a line of its own (issue #494). So does a macro use that expands to
// nothing before its `;`. Every `;` in the class body that no member's span
// holds goes, with the macro names before it; the line goes too when nothing
// else is on it.
void ClassSynopsis::omit_empty_declarations() {
    const clang::SourceRange braces = record_->getBraceRange();
    if (braces.isInvalid())
        return;
    const unsigned                                   body_end = cc_.file_offset(braces.getEnd());
    const std::vector<std::pair<unsigned, unsigned>> owned =
        record_->decls() | std::views::filter([](const clang::Decl* member) {
            return !member->isImplicit() && member->getBeginLoc().isValid() && member->getEndLoc().isValid();
        }) |
        std::views::transform([&](const clang::Decl* member) {
            const unsigned end = llvm::isa<clang::AccessSpecDecl>(member)
                                     ? cc_.token_end(cc_.sm.getFileLoc(member->getEndLoc()))
                                     : member_declaration_end(member, cc_);
            return std::pair{cc_.file_offset(member->getBeginLoc()), end};
        }) |
        std::ranges::to<std::vector>();
    const auto is_owned = [&](unsigned at) {
        return std::ranges::any_of(owned, [at](const auto& span) { return at >= span.first && at < span.second; });
    };
    // Where the current run of unowned tokens began: macro names waiting to
    // learn whether a `;` ends them. A run starts only where a declaration
    // can, after a `;`, a brace or an access label's `:`. Elsewhere an
    // unowned word is part of the declaration before it, as `const` is in
    // `using U = T const;`, whose recorded end is `T`.
    std::optional<unsigned> run_begin;
    bool                    at_boundary    = true;
    unsigned                directive_line = 0;
    // substrate generic algorithm: cursor scan: a token-at-a-time scan of the class body,
    // as deleted_tail makes, carrying the run of unowned tokens, whether a
    // declaration could start here, and the line of a preprocessing directive
    // from one token to the next.
    for (std::optional<clang::Token> tok =
             clang::Lexer::findNextToken(cc_.sm.getFileLoc(braces.getBegin()), cc_.sm, cc_.lang_opts);
         tok.has_value() && cc_.file_offset(tok->getLocation()) < body_end;
         tok = clang::Lexer::findNextToken(tok->getLocation(), cc_.sm, cc_.lang_opts)) {
        const unsigned at   = cc_.file_offset(tok->getLocation());
        const unsigned line = cc_.sm.getSpellingLineNumber(tok->getLocation());
        if (tok->is(clang::tok::hash) && buffer_.substr(line_start(at), at - line_start(at)).trim().empty())
            directive_line = line;
        if (line == directive_line)
            continue;
        const bool could_start = at_boundary || run_begin.has_value();
        at_boundary = tok->isOneOf(clang::tok::semi, clang::tok::l_brace, clang::tok::r_brace, clang::tok::colon);
        if (is_owned(at) || !could_start) {
            run_begin.reset();
            continue;
        }
        if (tok->is(clang::tok::raw_identifier)) {
            if (!run_begin)
                run_begin = at;
            continue;
        }
        if (!tok->is(clang::tok::semi)) {
            run_begin.reset();
            continue;
        }
        const unsigned begin = run_begin.value_or(at);
        run_begin.reset();
        const unsigned line_begin = line_start(begin);
        const unsigned end        = at + 1;
        const unsigned line_end   = static_cast<unsigned>(std::min<std::size_t>(buffer_.find('\n', end), class_end_));
        const bool     alone      = buffer_.substr(line_begin, begin - line_begin).trim().empty() &&
                                    buffer_.substr(end, line_end - end).trim().empty();
        const unsigned remove_begin = alone ? line_begin : begin;
        const unsigned remove_end   = alone ? past_newline(line_end) : end;
        out_.edits.push_back(SynopsisEdit{remove_begin, remove_end, ""});
        removed_ranges_.emplace_back(remove_begin, remove_end);
    }
}

void ClassSynopsis::finish_group() {
    if (current_group_ && !ref_groups_[*current_group_].live) {
        const RefGroup& group = ref_groups_[*current_group_];
        out_.edits.push_back(SynopsisEdit{group.begin, group.end, ""});
    }
}

void ClassSynopsis::open_groups_before(unsigned offset) {
    // substrate generic algorithm: cursor scan: advance a persistent cursor through an
    // ordered vector, closing each prior group exactly once. A range query
    // would still need both the cursor mutation and finish_group side effect.
    while (next_group_ < ref_groups_.size() && ref_groups_[next_group_].begin < offset) {
        finish_group();
        current_group_ = next_group_++;
    }
}

void ClassSynopsis::mark_survivor() {
    member_shown_ = true;
    if (current_label_ >= 0)
        labels_[static_cast<std::size_t>(current_label_)].survivor = true;
    if (current_group_)
        ref_groups_[*current_group_].live = true;
}

// The function members of a nested class that stays in the synopsis as a
// definition (issue #298). Its text used to be carried as written, so a
// nested member kept the body, the requires-clause and the `\omit`ted
// declaration that a direct member loses: `advance() requires ok<T>;` in the
// synopsis beside an item declaration `void advance();` and a *Constraints*
// paragraph. This applies to them the rules that are about one function and
// nothing around it, the same edits member_function makes, at any depth.
// Access labels, `\ref` groups and the private-member rule stay the
// enclosing class's alone: a nested class owns its own group headers, and has
// no roster for those to be read against.
//
// Called only for a nested class the member walk keeps whole, so none of
// these edits lands inside a range that walk removes or replaces.
void ClassSynopsis::nested_function_edits(const clang::CXXRecordDecl* nested) {
    // substrate generic algorithm: effect walk: a side-effecting fold into the shared
    // edit lists, recursing into the classes nested in this one.
    for (const clang::Decl* member : nested->decls()) {
        if (member->isImplicit() || member->getBeginLoc().isInvalid())
            continue;
        const clang::CXXRecordDecl* inner = llvm::dyn_cast<clang::CXXRecordDecl>(member);
        if (const auto* inner_tmpl = llvm::dyn_cast<clang::ClassTemplateDecl>(member))
            inner = inner_tmpl->getTemplatedDecl();
        if (inner != nullptr) {
            if (inner->isThisDeclarationADefinition() && !inner->isAnonymousStructOrUnion())
                nested_function_edits(inner);
            continue;
        }
        const clang::FunctionDecl* fn = member_function_or_template(member);
        if (fn == nullptr)
            continue;
        if (rules_.omit_set.count(fn->getCanonicalDecl()) != 0 || redeclared_friend(member, cc_.sm) ||
            suppresses_generated_entity(docblock_directives(member, cc_.sm))) {
            omit_line(member); // \omit / \merge / \elsewhere
            continue;
        }
        if (rules_.constraints_stated.contains(fn->getCanonicalDecl()))
            seebelow_edits_.append_range(requires_clause_removals(fn, cc_));
        if (fn->isDefaulted() || fn->isDeleted() || !fn->doesThisDeclarationHaveABody()) {
            if (const std::optional<DeletedTail> tail = deleted_tail(member, cc_)) {
                out_.edits.push_back(SynopsisEdit{tail->begin, tail->end, std::string(kDeletedTail)});
                removed_ranges_.emplace_back(tail->begin, tail->end);
            }
            continue;
        }
        const clang::Stmt* body = fn->getBody();
        if (body == nullptr)
            continue;
        const unsigned body_begin = spliced_tail_begin(fn, body, cc_.sm);
        const unsigned body_end   = cc_.token_end(body->getEndLoc());
        out_.edits.push_back(SynopsisEdit{body_begin, body_end, ";"});
        removed_ranges_.emplace_back(body_begin, body_end);
    }
}

// The source fields of an anonymous struct/union belong to its nested
// CXXRecordDecl; the direct FieldDecl/IndirectFieldDecl projections are
// implicit and were skipped. Keep the wrapper when any real descendant is
// exposition-only, rewrite those descendants in place, and do not expose
// unmarked storage through a private wrapper. False when `member` is not
// such a wrapper, or holds nothing exposition-only.
bool ClassSynopsis::anonymous_aggregate(const clang::Decl* member) {
    const auto* nested = llvm::dyn_cast<clang::CXXRecordDecl>(member);
    if (nested == nullptr || !nested->isAnonymousStructOrUnion())
        return false;
    const std::vector<RealRecordMember> descendants =
        real_record_members(nested, member->getAccess() == clang::AS_private);
    const bool has_expos = std::ranges::any_of(descendants, [&](const RealRecordMember& descendant) {
        const auto* named = llvm::dyn_cast<clang::NamedDecl>(descendant.decl);
        return named != nullptr && cc_.expos_set.contains(named->getCanonicalDecl());
    });
    if (!has_expos)
        return false;
    // substrate generic algorithm: effect walk: a conditional edit fold over the already
    // flattened descendants, preserving source order.
    for (const RealRecordMember& descendant : descendants) {
        const auto* named = llvm::dyn_cast<clang::NamedDecl>(descendant.decl);
        if (named != nullptr) {
            if (const auto it = cc_.expos_set.find(named->getCanonicalDecl()); it != cc_.expos_set.end()) {
                add_exposid(named, it->second);
                continue;
            }
        }
        if (descendant.effectively_private)
            omit_line(descendant.decl);
    }
    mark_survivor();
    return true;
}

// An exposition-only nested class (issue #80). Marked `\expos` alone it
// renders under its exposition name, definition and all; marked bare
// `\seebelow` as well it renders as a declaration, which is the shape
// [range.transform.view] prints -- the class is specified in its own
// subclause, and its state is not the synopsis's business. False when
// `member` is not one.
bool ClassSynopsis::exposition_nested_class(const clang::Decl*          member,
                                            const clang::CXXRecordDecl* nested_record,
                                            const clang::Decl*          expos_key) {
    if (nested_record == nullptr || nested_record->isAnonymousStructOrUnion() ||
        !nested_record->isThisDeclarationADefinition())
        return false;
    const auto it = cc_.expos_set.find(expos_key);
    if (it == cc_.expos_set.end())
        return false;
    const auto* named = llvm::cast<clang::NamedDecl>(member);
    if (docblock_directives(member, cc_.sm).seebelow) {
        const unsigned        record_begin = cc_.file_offset(nested_record->getBeginLoc());
        clang::SourceLocation end_loc      = cc_.end_of_token(member->getEndLoc());
        if (const std::optional<clang::Token> semi =
                clang::Lexer::findNextToken(member->getEndLoc(), cc_.sm, cc_.lang_opts);
            semi && semi->is(clang::tok::semi))
            end_loc = cc_.end_of_token(semi->getLocation());
        const unsigned        record_end = cc_.offset(end_loc);
        const std::string     sentinel   = out_.sentinel(SpanInfo{ir::SpanKind::ExposId, it->second, it->second});
        const llvm::StringRef tag        = nested_record->getKindName();
        out_.edits.push_back(SynopsisEdit{
            record_begin, record_end, std::string(tag.data(), tag.size()) + " " + sentinel + "; // exposition only"});
        // Nothing is edited inside a replaced range (design §3.4): an inner
        // edit is applied first and its overlap watermark would then
        // suppress this one, leaving the definition in the synopsis.
        removed_ranges_.emplace_back(record_begin, record_end);
    } else {
        add_exposid(named, it->second);
        nested_function_edits(nested_record);
    }
    mark_survivor();
    return true;
}

// An `\expos` static data member, or static data member template, renders
// like exposition-only data (issue #172). A template's name and `;` are its
// templated declaration's. False when `member` is not one.
bool ClassSynopsis::exposition_static_member(const clang::Decl* member) {
    if (!llvm::isa<clang::VarDecl, clang::VarTemplateDecl>(member))
        return false;
    const auto it = cc_.expos_set.find(member->getCanonicalDecl());
    if (it == cc_.expos_set.end())
        return false;
    const clang::NamedDecl* named = llvm::cast<clang::NamedDecl>(member);
    if (const auto* var_tmpl = llvm::dyn_cast<clang::VarTemplateDecl>(member))
        named = var_tmpl->getTemplatedDecl();
    add_exposid(named, it->second);
    if (docblock_directives(member, cc_.sm).seebelow) {
        const std::string sentinel = out_.sentinel(SpanInfo{ir::SpanKind::SeeBelow, "SEEBELOW", ""});
        add_initializer_edit(
            out_.edits, llvm::cast<clang::VarDecl>(named), buffer_, class_begin_, cc_, "= " + sentinel);
    }
    mark_survivor();
    return true;
}

void ClassSynopsis::member_alias(const clang::TypeAliasDecl* alias) {
    // A documented alias gets a standalone member index on its itemdecl. An
    // unmarked alias is synopsis-only, so index its name here instead.
    // Exposition names already occupy this byte range with an ExposId span
    // and cannot be nested in CodeText.
    if (!has_docblock(alias, cc_.sm) && !cc_.expos_set.contains(alias->getCanonicalDecl()))
        add_library_index(alias, record_->getNameAsString());
    // An `\expos` alias renders like exposition-only data: exposid name,
    // `// exposition only` tail, and its uses elsewhere in the class
    // rewritten by the expos-use pass -- the fixit the private
    // `using type = raw;` leakage error offers (issue #7).
    if (const auto it = cc_.expos_set.find(alias->getCanonicalDecl()); it != cc_.expos_set.end())
        add_exposid(alias, it->second);
    if (const auto mask = alias_mask(docblock_directives(alias, cc_.sm))) {
        if (const auto range = alias_rhs_source_range(alias, cc_)) {
            const unsigned begin = cc_.offset(range->getBegin());
            const unsigned end   = cc_.token_end(range->getEnd());
            if (end > begin) {
                const ir::SpanKind kind =
                    *mask == AliasMask::ImplDefined ? ir::SpanKind::ImplDefined : ir::SpanKind::SeeBelow;
                const std::string display  = *mask == AliasMask::ImplDefined ? "implementation-defined" : "SEEBELOW";
                const std::string sentinel = out_.sentinel(SpanInfo{kind, display, ""});
                seebelow_edits_.push_back(SynopsisEdit{begin, end, sentinel});
            }
        }
    }
    mark_survivor();
}

// A shown member function: its body spliced to `;`, its masks applied, and
// its requires-clause cut to what the synopsis states.
void ClassSynopsis::member_function(const clang::Decl* member, const clang::FunctionDecl* fn) {
    if (rules_.omit_set.count(fn->getCanonicalDecl()) != 0) {
        omit_line(member); // \omit / \merge
        return;
    }

    if (const auto it = cc_.expos_set.find(fn->getCanonicalDecl()); it != cc_.expos_set.end())
        add_exposid(fn, it->second);
    mark_survivor();

    // A requires-clause the item declaration states as *Constraints* is not
    // in the synopsis either (issue #281): the two used to disagree, and the
    // draft's class synopses do not repeat a clause the *Constraints*
    // paragraph states. Dominant, like the see-below edits, since a qualifier
    // or exposition-only edit may sit inside the clause. Otherwise the clause
    // stays, and a survivor of `\merge`d twins says only what the pair
    // shares; a cut inside a clause that is going whole would overlap its
    // removal and suppress it.
    if (rules_.constraints_stated.contains(fn->getCanonicalDecl()))
        seebelow_edits_.append_range(requires_clause_removals(fn, cc_));
    else
        seebelow_edits_.append_range(twin_cut_edits(fn, cc_));

    // Bare \seebelow replaces the return type. The named targets replace only
    // the operand of noexcept(...) / explicit(...), leaving the keyword and
    // parentheses in authored source. `--synopsis-parameter-names drop`
    // (issue #385): the draft's synopses mostly declare parameters unnamed,
    // and the item declaration names them.
    if (rules_.drop_parameter_names)
        std::ranges::for_each(parameter_name_ranges(fn, cc_), [&](const auto& name) {
            out_.edits.push_back(SynopsisEdit{name.first, name.second, ""});
        });
    const auto marked = rules_.mask_map.find(fn->getCanonicalDecl());
    // A targeted `\omit` leaves its part of the declaration out (issue #385).
    if (marked != rules_.mask_map.end() && marked->second.omit)
        if (const auto omitted = omit_byte_range(fn, *marked->second.omit, cc_))
            seebelow_edits_.push_back(SynopsisEdit{omitted->first, omitted->second, ""});
    if (marked != rules_.mask_map.end() && marked->second.seebelow) {
        if (const auto range = seebelow_source_range(fn, *marked->second.seebelow)) {
            const unsigned begin = cc_.offset(range->getBegin());
            const unsigned end   = cc_.token_end(range->getEnd());
            if (end > begin) {
                const std::string sentinel =
                    out_.sentinel(SpanInfo{beman::specgen::ir::SpanKind::SeeBelow, "SEEBELOW", ""});
                seebelow_edits_.push_back(SynopsisEdit{begin, end, sentinel});
            }
        }
    }

    const auto freestanding         = rules_.freestanding_map.find(fn->getCanonicalDecl());
    const auto freestanding_comment = [&]() -> std::string_view {
        if (freestanding == rules_.freestanding_map.end())
            return {};
        return freestanding->second == FreestandingKind::Deleted ? " // freestanding-deleted" : " // freestanding";
    }();

    // Clang may synthesize a CompoundStmt for an explicitly defaulted special
    // member once it is ODR-used. That is not authored source: its range can
    // be the final character of `default`, and splicing it would turn
    // `= default;` into `= defaul;;`.
    if (fn->isDefaulted() || fn->isDeleted() || !fn->doesThisDeclarationHaveABody()) {
        // A deleted tail reads `= delete;` however the header spells it
        // (issue #282). Nothing is edited inside it, as for any replaced
        // range.
        if (const std::optional<DeletedTail> tail = deleted_tail(member, cc_)) {
            out_.edits.push_back(SynopsisEdit{tail->begin, tail->end, std::string(kDeletedTail)});
            removed_ranges_.emplace_back(tail->begin, tail->end);
        }
        if (!freestanding_comment.empty()) {
            const unsigned semi_end = member_declaration_end(fn, cc_);
            out_.edits.push_back(SynopsisEdit{semi_end, semi_end, std::string(freestanding_comment)});
        }
        return;
    }
    const clang::Stmt* body = fn->getBody();
    if (body == nullptr)
        return;

    const unsigned body_begin = spliced_tail_begin(fn, body, cc_.sm);
    const unsigned body_end   = cc_.token_end(body->getEndLoc());
    out_.edits.push_back(SynopsisEdit{body_begin, body_end, std::format(";{}", freestanding_comment)});
    removed_ranges_.emplace_back(body_begin, body_end);
}

// One member, by the first rule that speaks for it. Bodies of in-class
// function definitions (including hidden friends) splice down to a bare `;`;
// `= default`/`= delete` members fall through untouched (design §3.4). A
// member in `omit_set` (`\omit`/`\merge`) is removed whole, and an unmarked
// *private* member is omitted (design §6: private data/functions are
// exposition, not interface). An expos member renders its name as an
// `\exposid` span; anything shown marks its access label as surviving.
void ClassSynopsis::walk_member(const clang::Decl* member) {
    const DeclarationTrace trace("placing in its class synopsis", member, cc_.sm);
    if (!member->isImplicit() && member->getBeginLoc().isValid())
        open_groups_before(cc_.file_offset(member->getBeginLoc()));
    if (const auto* access = llvm::dyn_cast<clang::AccessSpecDecl>(member)) {
        labels_.push_back(AccessLabel{member, access->getAccess(), false, member_shown_});
        current_label_ = static_cast<long>(labels_.size()) - 1;
        return;
    }
    if (member->isImplicit())
        return; // injected class name, implicit special members: no source text

    // A direct class-scope static_assert is a Mandate on instantiating the
    // class template, not part of the library synopsis (design §5.2).
    // derive_class_mandates turns every such declaration into the adjacent
    // general-subclause paragraph; remove it here regardless of access, since
    // StaticAssertDecl itself commonly reports AS_none.
    //
    // A friend declaration of a function declared at namespace scope only
    // grants access; the function's line is its own (issue #441).
    //
    // Every suppressing marker applies to every authored member kind, not
    // just functions in build_omit_set. In particular, `\elsewhere` may
    // promise that a paper hand-authors a data member or alias while this
    // generated synopsis leaves it out (issue #113).
    if (llvm::isa<clang::StaticAssertDecl>(member) || redeclared_friend(member, cc_.sm) ||
        suppresses_generated_entity(docblock_directives(member, cc_.sm))) {
        omit_line(member);
        return;
    }

    if (anonymous_aggregate(member))
        return;

    // Private, unmarked members are exposition, not interface: drop them
    // (design §6). A member function template is represented by its
    // FunctionTemplateDecl wrapper here, while expos_set is keyed to the
    // underlying FunctionDecl's canonical declaration.
    const clang::FunctionDecl* member_fn = member_function_or_template(member);
    const clang::Decl* expos_key = member_fn != nullptr ? member_fn->getCanonicalDecl() : member->getCanonicalDecl();
    if (member->getAccess() == clang::AS_private && !rules_.keep_private &&
        cc_.expos_set.find(expos_key) == cc_.expos_set.end()) {
        omit_line(member);
        return;
    }

    const clang::CXXRecordDecl* nested_record = llvm::dyn_cast<clang::CXXRecordDecl>(member);
    if (const auto* nested_tmpl = llvm::dyn_cast<clang::ClassTemplateDecl>(member))
        nested_record = nested_tmpl->getTemplatedDecl();
    if (exposition_nested_class(member, nested_record, expos_key))
        return;

    if (const auto* field = llvm::dyn_cast<clang::FieldDecl>(member)) {
        if (const auto it = cc_.expos_set.find(field->getCanonicalDecl()); it != cc_.expos_set.end())
            add_exposid(field, it->second);
        mark_survivor(); // a shown (public or expos) data member
        return;
    }

    if (exposition_static_member(member))
        return;

    if (const auto* alias = llvm::dyn_cast<clang::TypeAliasDecl>(member)) {
        member_alias(alias);
        return;
    }

    if (member_fn == nullptr) {
        // A shown non-function member (type alias, nested type, ...). A
        // nested class shown as a definition has function members of its own
        // to bring into line.
        if (nested_record != nullptr && nested_record->isThisDeclarationADefinition() &&
            !nested_record->isAnonymousStructOrUnion())
            nested_function_edits(nested_record);
        mark_survivor();
        return;
    }
    member_function(member, member_fn);
}

// Drop `private:`/`protected:` labels whose entire section was omitted --
// and, in a struct or union, a `public:` label with nothing rendered before
// it: default member access is already public there, so once the preceding
// private section is elided the label says nothing (issue #7). In a class
// the leading `public:` stays, as every draft class synopsis writes it.
void ClassSynopsis::drop_orphaned_labels() {
    const auto orphaned_label = [this](const AccessLabel& label) {
        if (!label.survivor && (label.access == clang::AS_private || label.access == clang::AS_protected))
            return true;
        return label.access == clang::AS_public && !record_->isClass() && !label.anything_before;
    };
    // substrate generic algorithm: effect walk: the filtering is real (views::filter,
    // above), but what remains is a call into the same omit_line fold the
    // member walk feeds -- not a build-a-container step, just triggering a
    // side effect per matching element. `std::ranges::for_each` would swap
    // the `for` keyword for a call and change nothing else, and no other tree
    // file reaches for it for exactly that reason.
    for (const AccessLabel& label : labels_ | std::views::filter(orphaned_label))
        omit_line(label.decl);
}

bool ClassSynopsis::inside_removed(unsigned begin, unsigned end) const {
    return std::ranges::any_of(removed_ranges_, [&](const auto& r) { return begin >= r.first && end <= r.second; });
}

// Namespace qualifiers (design §3.5): drop `std::` and the header's own
// namespace wherever they were written inside the class, and spell each use
// of an exposition-only name as its exposid. A qualifier inside a member that
// was removed wholesale -- or inside a spliced-away in-class body -- is
// already gone with it; emitting it too would be an edit nested inside
// another, which suppresses the removal instead (see removed_ranges_).
void ClassSynopsis::respell_names() {
    // The record's own rewrites, plus the template head's: two roots, because
    // no single AST node spans both without spanning the record twice.
    std::vector<std::pair<unsigned, unsigned>> qualifier_edits =
        namespace_qualifier_edits(const_cast<clang::CXXRecordDecl*>(record_), cc_);
    std::vector<MarkedUse> uses = marked_uses(const_cast<clang::CXXRecordDecl*>(record_), cc_);
    if (const clang::TemplateParameterList* head_params = head_parameters(head_decl_)) {
        const auto gather = [&](auto* node) {
            qualifier_edits.append_range(namespace_qualifier_edits(node, cc_));
            uses.append_range(marked_uses(node, cc_));
        };
        // substrate generic algorithm: effect walk: a for_each-shaped walk driving the
        // gather's side effect over two unlike roots -- the parameters, then
        // the clause -- not a transform building a container.
        for (const clang::NamedDecl* param : *head_params)
            gather(const_cast<clang::NamedDecl*>(param));
        if (const clang::Expr* clause = head_params->getRequiresClause())
            gather(const_cast<clang::Expr*>(clause));
    }

    out_.edits.append_range(qualifier_edits | std::views::filter([&](const auto& p) {
                                return p.first >= class_begin_ && p.second <= class_end_ &&
                                       !inside_removed(p.first, p.second);
                            }) |
                            std::views::transform([](const auto& p) { return SynopsisEdit{p.first, p.second, ""}; }));

    // substrate generic algorithm: effect walk: each use allocates a unique sentinel while
    // conditionally emitting its qualifier deletion, so this is a stateful
    // flat-map into two coupled outputs rather than a transform.
    for (const MarkedUse& use : uses) {
        if (use.name_begin < class_begin_ || use.name_end > class_end_ || inside_removed(use.name_begin, use.name_end))
            continue;
        const std::string sentinel = out_.sentinel(SpanInfo{use.kind, use.display, use.display});
        out_.edits.push_back(SynopsisEdit{use.name_begin, use.name_end, sentinel});
        if (use.qualifier_end > use.qualifier_begin)
            out_.edits.push_back(SynopsisEdit{use.qualifier_begin, use.qualifier_end, ""});
    }
}

// One plain comment, by its range in `raw` (a line of a `//` run, or a
// `/* */` whole), turned into at most one edit.
void ClassSynopsis::plain_comment_edit(unsigned raw_begin, llvm::StringRef raw, std::size_t begin, std::size_t end) {
    const std::size_t lead = raw.slice(begin, end).find_first_not_of(" \t");
    if (lead == llvm::StringRef::npos)
        return;
    const llvm::StringRef text  = raw.slice(begin + lead, end);
    const unsigned        start = raw_begin + static_cast<unsigned>(begin + lead);
    if (const auto marker = synopsis_comment_marker(text)) {
        out_.edits.push_back(SynopsisEdit{
            start + static_cast<unsigned>(marker->first), start + static_cast<unsigned>(marker->second), ""});
        return;
    }
    if (rules_.keep_comments || (text.starts_with("//") && parse_ref(std::string_view(text.data(), text.size()))))
        return;
    unsigned          remove_begin = start;
    unsigned          remove_end   = raw_begin + static_cast<unsigned>(end);
    const unsigned    line_begin   = line_start(remove_begin);
    const std::size_t code_end     = buffer_.substr(line_begin, remove_begin - line_begin).find_last_not_of(" \t");
    if (code_end == llvm::StringRef::npos) {
        // On lines of its own: the indentation and the newline go too, so
        // nothing is left between the members it sat among.
        remove_begin = line_begin;
        remove_end   = past_newline(remove_end);
    } else {
        // After a declaration on its line: the spaces before it go, and the
        // newline stays.
        remove_begin = line_begin + static_cast<unsigned>(code_end) + 1;
    }
    out_.edits.push_back(SynopsisEdit{remove_begin, remove_end, ""});
}

// Comments (design §1). Any raw comment inside the class span carrying
// specgen markup (`//!`, `/*!`) or Doxygen (`///`, `/** */`) is removed
// outright: the draft does not print implementation documentation. Of the
// plain ones, a synopsis keeps what it recognizes or the author marks (issue
// #280): a `\ref{...}` group header, and a comment starting `\syn`, printed
// without the marker. Every other plain comment is the implementation's, and
// is dropped, so that a class in an annotated header is somewhere an
// implementation note can be written. Five in six of the comments in the
// draft's own synopses are forms specgen reads as structure or writes itself
// from a marker; the free text is what `\syn` is for. `keep_comments` is the
// earlier rule, under which every plain comment stayed.
void ClassSynopsis::strip_comments() {
    if (comments_ == nullptr)
        return;
    // substrate generic algorithm: cursor scan: the offset-bounds check is filtered above,
    // but what a surviving comment turns into (stripped_comment_start's scan,
    // the line-start recomputation, the trailing \r\n absorption) is a
    // conditional, multi-step computation of its SynopsisEdits -- a
    // filter-map with no std::ranges name (there is no views::filter_map),
    // and the optional-then-filter-then-transform pattern that would fake one
    // is harder to read than this loop.
    for (const auto& [offset, comment] : *comments_ | std::views::filter([&](const auto& kv) {
             return kv.first >= class_begin_ && kv.first < class_end_ && !inside_removed(kv.first, kv.first);
         })) {
        const llvm::StringRef            raw_text    = comment->getRawText(cc_.sm);
        const std::optional<std::size_t> markup_from = stripped_comment_start(raw_text);
        const unsigned                   raw_begin   = cc_.offset(comment->getSourceRange().getBegin());
        const std::size_t                plain_end   = markup_from.value_or(raw_text.size());
        // The plain part ahead of any markup: a `/* */` comment is one unit,
        // and a run of `//` lines, which Clang merges into one raw comment, is
        // taken a line at a time, since a `\ref` header and an implementation
        // note commonly share one.
        if (raw_text.starts_with("/*")) {
            plain_comment_edit(raw_begin, raw_text, 0, plain_end);
        } else {
            // substrate generic algorithm: cursor scan: a physical-line scan that keeps
            // each line's byte offset, as the ref-group scan does.
            for (std::size_t begin = 0; begin < plain_end;) {
                const std::size_t newline = raw_text.find('\n', begin);
                plain_comment_edit(raw_begin, raw_text, begin, std::min(newline, plain_end));
                if (newline == llvm::StringRef::npos)
                    break;
                begin = newline + 1;
            }
        }
        if (!markup_from)
            continue;
        // Strip from the first non-draft line on, so a `\ref` group header
        // merged into the same RawComment survives in the synopsis.
        unsigned       comment_begin = raw_begin + static_cast<unsigned>(*markup_from);
        const unsigned comment_end   = past_newline(cc_.token_end(comment->getSourceRange().getEnd()));
        // Take the whole line(s): the indentation before the markup and the
        // newline after it, so a stripped docblock leaves no blank gap
        // between the members it sat among.
        const unsigned line_begin = line_start(comment_begin);
        if (buffer_.substr(line_begin, comment_begin - line_begin).find_first_not_of(" \t") == llvm::StringRef::npos)
            comment_begin = line_begin;
        out_.edits.push_back(SynopsisEdit{comment_begin, comment_end, ""});
    }
}

beman::specgen::ir::CodeText ClassSynopsis::extract() {
    name_the_class();
    collect_ref_groups();

    // substrate generic algorithm: effect walk: a fold into the edits, labels and removed
    // ranges with several branches per member, walked in `record_`'s own
    // class-body order -- the order the members were written in the header,
    // not a derived one. That order is a contract, not an accident: it is
    // what lets in-class members interleave correctly with their out-of-line
    // siblings later.
    for (const clang::Decl* member : record_->decls())
        walk_member(member);
    omit_empty_declarations();
    open_groups_before(class_end_);
    finish_group();

    drop_orphaned_labels();
    respell_names();
    // substrate generic algorithm: cursor scan: each dominant edit erases any nested edits
    // already accumulated, so applying the sequence mutates the same target
    // collection that it consumes conceptually rather than transforming it.
    for (SynopsisEdit& edit : seebelow_edits_)
        add_dominant_edit(out_.edits, std::move(edit));
    strip_comments();

    std::string text = buffer_.substr(class_begin_, class_end_ - class_begin_).str();
    text += ';'; // the token after `}`, not part of [class_begin_, class_end_).

    // Apply edits back to front (by descending begin) so an earlier edit's
    // offsets are never invalidated by a later one applied first. Overlapping
    // edits are skipped rather than applied: a whole-line removal (an omitted
    // member) subsumes any qualifier/expos edit inside it, and applying both
    // would corrupt the text.
    out_.apply(text, class_begin_, class_end_);

    // The surviving `\ref{...}` group headers become Ref sentinels. Run here,
    // on the post-edit text, rather than as SynopsisEdits: an edit landing
    // inside a docblock that a whole-line removal also covers would trip the
    // overlap watermark and suppress the *removal*, leaving the docblock in
    // the synopsis. Scanning after the edits means only text that actually
    // survives is scanned, which is also the only text a span can
    // legitimately point into.
    text = apply_ref_sentinels(std::move(text), out_.span_n, out_.sentinels);

    // Normalization steps 2-3 (design §3.6): reformat with the draft
    // FormatStyle, then recover any spans from the sentinels spliced in
    // above. Formatting runs *before* span recovery -- span offsets are only
    // ever computed against already-formatted text, never the other way
    // around.
    const llvm::StringRef record_tag = record_->getKindName();
    return format_and_recover(
        drop_blank_lines_before_close(expand_specifier_macros(std::move(text), cc_.specifier_macros)),
        out_.sentinels,
        std::string_view(record_tag.data(), record_tag.size()),
        kNamespaceIndent);
}

} // namespace

beman::specgen::ir::CodeText extract_synopsis(const clang::CXXRecordDecl* record,
                                              const CodeContext&          cc,
                                              const SynopsisRules&        rules,
                                              const clang::Decl*          head_decl) {
    const DeclarationTrace trace("extracting the synopsis of", record, cc.sm);
    return ClassSynopsis(record, cc, rules, head_decl).extract();
}

std::string ExtractionEdits::sentinel(SpanInfo info) {
    std::string name = span_sentinel(span_n++);
    sentinels[name]  = std::move(info);
    return name;
}

void ExtractionEdits::apply(std::string& text, unsigned text_begin, unsigned text_end) {
    sort_back_to_front(edits);
    unsigned applied_begin = text_end + 1; // lowest offset touched so far
    // substrate generic algorithm: scatter: a mutation whose correctness depends on
    // descending position is a scatter, not a fold in disguise. The
    // `applied_begin` watermark skips an edit whose end reaches into
    // territory a further-right edit already consumed.
    for (const SynopsisEdit& edit : edits) {
        if (edit.end > applied_begin)
            continue; // overlaps an already-applied (further-right) edit
        text.replace(edit.begin - text_begin, edit.end - edit.begin, edit.replacement);
        applied_begin = edit.begin;
    }
}

void add_declaration_masks(ExtractionEdits&        out,
                           const DeclarationMasks& masks,
                           llvm::StringRef         buffer,
                           unsigned                text_begin,
                           unsigned                text_end,
                           const Source&           src) {
    if (const clang::VarDecl* unspecified = masks.unspecified) {
        // The declared type, masked whole: a dominant edit, so a qualifier
        // drop or expos-use rewrite inside the spelling loses to the mask
        // instead of tripping the watermark (the alias RHS rule). Whole means
        // every token from the type's first through to the declared name,
        // which the TypeLoc bounds at neither end: a leading cv-qualifier is
        // outside it (cv_run_begin), and so is the space a declarator
        // operator eats. Masking the TypeLoc alone left the `const` of
        // `const T &obj` standing against the placeholder and lost the space
        // before the name (issue #33).
        const clang::TypeSourceInfo* tsi = unspecified->getTypeSourceInfo();
        const clang::SourceRange range   = tsi != nullptr ? tsi->getTypeLoc().getSourceRange() : clang::SourceRange{};
        if (range.isValid()) {
            const unsigned name_begin = src.offset(unspecified->getLocation());
            const unsigned type_begin = cv_run_begin(buffer, src.offset(range.getBegin()), text_begin);
            if (type_begin >= text_begin && name_begin > type_begin) {
                const std::string sentinel =
                    out.sentinel(SpanInfo{beman::specgen::ir::SpanKind::Placeholder, "unspecified", "unspecified"});
                // The separating space is the mask's own: the declarator
                // operator that used to carry it is inside the span now.
                add_dominant_edit(out.edits, SynopsisEdit{type_begin, name_begin, sentinel + " "});
            }
        }
        // The initializer is implementation all the way down; the draft
        // writes the declaration alone. (see_below below is the same idea for
        // the kinds whose definition, rather than whose declared type, is the
        // implementation.)
        add_initializer_edit(out.edits, unspecified, buffer, text_begin, src);
    }

    // The definition, masked whole: an alias's RHS or a concept's
    // constraint-expression (issue #50). A dominant edit for the same reason
    // the declared-type mask is one -- a qualifier drop or expos-use rewrite
    // inside the masked spelling loses to the mask rather than tripping the
    // watermark.
    if (masks.see_below && masks.see_below->isValid()) {
        const unsigned begin = src.offset(masks.see_below->getBegin());
        const unsigned end   = src.token_end(masks.see_below->getEnd());
        if (begin >= text_begin && end > begin && end <= text_end) {
            const std::string sentinel =
                out.sentinel(SpanInfo{beman::specgen::ir::SpanKind::SeeBelow, "SEEBELOW", ""});
            add_dominant_edit(out.edits, SynopsisEdit{begin, end, sentinel});
        }
    }

    if (masks.uninitialized != nullptr)
        add_initializer_edit(out.edits, masks.uninitialized, buffer, text_begin, src);
    if (masks.initialized_below != nullptr) {
        const std::string sentinel = out.sentinel(SpanInfo{ir::SpanKind::SeeBelow, "SEEBELOW", ""});
        add_initializer_edit(out.edits, masks.initialized_below, buffer, text_begin, src, "= " + sentinel);
    }
}

beman::specgen::ir::CodeText extract_freestanding_declaration(const clang::NamedDecl* named,
                                                              const CodeContext&      cc,
                                                              const FreestandingForm& form,
                                                              const DeclarationMasks& masks) {
    // From the attributes written before it (issue #492).
    const clang::SourceLocation begin_loc  = declaration_begin(named, cc);
    const unsigned              decl_begin = cc.offset(begin_loc);

    clang::SourceLocation end_loc = cc.end_of_token(named->getEndLoc());
    if (const std::optional<clang::Token> semi = clang::Lexer::findNextToken(named->getEndLoc(), cc.sm, cc.lang_opts);
        semi && semi->is(clang::tok::semi))
        end_loc = cc.end_of_token(semi->getLocation());
    const unsigned decl_end = cc.offset(end_loc);

    const llvm::StringRef buffer = file_buffer(cc.sm, begin_loc);
    std::string           text   = buffer.substr(decl_begin, decl_end - decl_begin).str();
    if (form.exposition)
        text += " // exposition only";

    ExtractionEdits out;

    // The declared name's own token, which for an alias template is not where
    // getLocation() points (declared_name_location).
    const clang::SourceLocation name_loc   = declared_name_location(named);
    const unsigned              name_begin = cc.offset(name_loc);
    const unsigned              name_end   = cc.token_end(name_loc);

    const auto marked = cc.expos_set.find(named->getCanonicalDecl());
    if (marked != cc.expos_set.end()) {
        const std::string sentinel =
            out.sentinel(SpanInfo{beman::specgen::ir::SpanKind::ExposId, marked->second, marked->second});
        out.edits.push_back(SynopsisEdit{name_begin, name_end, sentinel});
    } else if (name_begin >= decl_begin && name_end <= decl_end && name_end > name_begin) {
        // An itemdecl's declarator takes its specified namespace (design
        // §3.5, issue #209), the way the draft writes `ranges::copy`; an
        // exposition-only declaration is a synopsis enclosed in that
        // namespace instead, so the two never combine. A concept's own name
        // is the defining entry of the concept index, as the draft writes
        // `concept @\deflibconcept{range}@` (issue #539).
        std::string name = text.substr(name_begin - decl_begin, name_end - name_begin);
        if (llvm::isa<clang::ConceptDecl>(named))
            name = out.sentinel(SpanInfo{beman::specgen::ir::SpanKind::ConceptDefinition, name, name});
        if (!form.declarator_qualifier.empty())
            name = std::string(form.declarator_qualifier) + "::" + name;
        if (llvm::isa<clang::ConceptDecl>(named) || !form.declarator_qualifier.empty())
            out.edits.push_back(SynopsisEdit{name_begin, name_end, std::move(name)});
    }

    out.edits.append_range(
        namespace_qualifier_edits(const_cast<clang::NamedDecl*>(named), cc) |
        std::views::filter([&](const auto& range) { return range.first >= decl_begin && range.second <= decl_end; }) |
        std::views::transform([](const auto& range) { return SynopsisEdit{range.first, range.second, ""}; }));
    // substrate generic algorithm: scatter: the declaration's resolved uses allocate
    // sentinels while scattering name and optional qualifier edits.
    for (const MarkedUse& use : marked_uses(const_cast<clang::NamedDecl*>(named), cc)) {
        if (use.name_begin < decl_begin || use.name_end > decl_end)
            continue;
        const std::string sentinel = out.sentinel(SpanInfo{use.kind, use.display, use.display});
        out.edits.push_back(SynopsisEdit{use.name_begin, use.name_end, sentinel});
        if (use.qualifier_end > use.qualifier_begin)
            out.edits.push_back(SynopsisEdit{use.qualifier_begin, use.qualifier_end, ""});
    }

    add_declaration_masks(out, masks, buffer, decl_begin, decl_end, cc);
    out.apply(text, decl_begin, decl_end);
    // An exposition-only declaration is a standalone synopsis, indented inside
    // `namespace std {` once formatted; every other caller's is an itemdecl.
    return format_and_recover(expand_specifier_macros(std::move(text), cc.specifier_macros),
                              out.sentinels,
                              form.record_tag,
                              form.exposition ? kNamespaceIndent : 0,
                              form.context);
}

beman::specgen::ir::CodeText
extract_namespace_expos_synopsis(const clang::NamedDecl* named, const CodeContext& cc, const DeclarationMasks& masks) {
    // An exposition-only class template (issue #23) keeps the draft's
    // template-head line break, the same FormatStyle nudge every record
    // extraction passes; the non-record kinds format as before.
    std::optional<std::string_view> record_tag;
    const clang::CXXRecordDecl*     record = llvm::dyn_cast<clang::CXXRecordDecl>(named);
    if (const auto* tmpl = llvm::dyn_cast<clang::ClassTemplateDecl>(named))
        record = tmpl->getTemplatedDecl();
    if (record != nullptr) {
        const llvm::StringRef tag = record->getKindName();
        record_tag                = std::string_view(tag.data(), tag.size());
    }
    return extract_freestanding_declaration(named, cc, {.exposition = true, .record_tag = record_tag}, masks);
}

} // namespace beman::specgen::frontend
