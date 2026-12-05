// include/beman/specgen/frontend/foreign_names.hpp               -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// The names the leakage check (design §9) compares: the paper's own
// entities, and the namespaces and declarations from outside it that a
// document names.

#ifndef BEMAN_SPECGEN_FRONTEND_FOREIGN_NAMES_HPP
#define BEMAN_SPECGEN_FRONTEND_FOREIGN_NAMES_HPP

#include <beman/specgen/document_build.hpp>
#include <beman/specgen/ir.hpp>
#include <beman/specgen/frontend/declaration_masks.hpp>
#include <beman/specgen/frontend/document_files.hpp>

#include <clang/AST/Decl.h>
#include <clang/AST/DeclBase.h>
#include <clang/AST/DeclCXX.h>
#include <clang/Basic/LangOptions.h>
#include <clang/Basic/SourceManager.h>

#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace beman::specgen::frontend {

std::optional<std::vector<std::string>> collect_paper_entities(const std::vector<clang::Decl*>& decls,
                                                               const clang::SourceManager&      sm);

// `specified` (design §3.5, issue #209): the namespaces that render as part
// of the interface, so a qualifier naming one survives the mapping without
// being foreign -- `views::null_term` is the draft's own spelling.
std::vector<beman::specgen::ir::ForeignNamespace>
collect_foreign_namespaces(const std::vector<clang::Decl*>& decls,
                           const std::set<std::string>&     drop,
                           const std::set<std::string>&     specified = {});

std::vector<beman::specgen::ir::ForeignDeclaration>
collect_foreign_declarations(const std::vector<clang::Decl*>&                 decls,
                             const std::map<const clang::Decl*, std::string>& expos,
                             const clang::SourceManager&                      sm,
                             const DocumentFiles&                             doc);

// Every name the header declares in an implementation namespace (see
// flattened_namespace) without `\expos`, `\omit` or a docblock: a name the
// mapping publishes under the enclosing namespace (issue #482). A name some
// declaration outside such a namespace also has is left out, as
// collect_foreign_declarations leaves out a shared spelling.
std::vector<beman::specgen::ir::ImplementationRecord>
collect_implementation_records(const std::vector<clang::Decl*>&                 decls,
                               const std::set<std::string>&                     drop,
                               const std::set<std::string>&                     specified,
                               const std::map<const clang::Decl*, std::string>& expos,
                               const std::set<const clang::Decl*>&              omitted,
                               const clang::SourceManager&                      sm);

} // namespace beman::specgen::frontend

#endif // BEMAN_SPECGEN_FRONTEND_FOREIGN_NAMES_HPP
