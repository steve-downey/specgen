// src/smd/algorithms_check/marker.hpp                              -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#ifndef INCLUDED_SMD_ALGORITHMS_CHECK_MARKER
#define INCLUDED_SMD_ALGORITHMS_CHECK_MARKER

// How a marker comment is read. Every check whose escape is a marker
// comment reads it here, so that the checks agree on what "marked" means.

#include <clang/Basic/SourceLocation.h>
#include <clang/Basic/SourceManager.h>

#include <llvm/ADT/SmallVector.h>
#include <llvm/ADT/StringRef.h>

#include <optional>
#include <string>

namespace smd::algorithms_check {

// Whether the first non-blank characters of `line` open or continue a
// comment: `//`, `/*`, or a block comment's continuation `*`.
bool is_comment_line(llvm::StringRef line);

// The line that carries `marker` for `site`: its own line (the
// trailing-comment form), or one in the contiguous run of comment lines
// directly above it (the block form). A marker separated from its site by
// code marks nothing. An unreadable buffer is reported as marked by an empty
// line, since there is nothing to read and so nothing to report.
std::optional<llvm::StringRef>
marker_line(const clang::SourceManager& sm, clang::SourceLocation site, llvm::StringRef marker);

// Whether the text after `marker` on `line` opens with one of `kinds`: `: `,
// then the kind, ending at a word boundary. The kind `implements_kind` must
// be followed by the name of what the loop implements. An empty line is an
// unreadable buffer and passes, and so does any line when `kinds` is empty.
bool reason_has_kind(llvm::StringRef                          line,
                     llvm::StringRef                          marker,
                     const llvm::SmallVector<std::string, 8>& kinds,
                     llvm::StringRef                          implements_kind);

// The entries of a `;`-separated option value, each trimmed, the empty ones
// dropped.
llvm::SmallVector<std::string, 8> split_list(llvm::StringRef value);

// The kinds as a message spells them: each quoted, `implements_kind` with
// its `<name>`, the last joined by "or".
std::string spelled_kinds(const llvm::SmallVector<std::string, 8>& kinds, llvm::StringRef implements_kind);

} // namespace smd::algorithms_check

#endif // INCLUDED_SMD_ALGORITHMS_CHECK_MARKER
