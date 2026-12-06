// src/beman/specgen/frontend/declaration_trace.cpp               -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/frontend/declaration_trace.hpp>

#include <clang/AST/Decl.h>
#include <clang/AST/DeclBase.h>
#include <clang/Basic/SourceManager.h>
#include <llvm/Support/Casting.h>
#include <llvm/Support/raw_ostream.h>

namespace beman::specgen::frontend {

DeclarationTrace::DeclarationTrace(const char* doing, const clang::Decl* decl, const clang::SourceManager& sm)
    : doing_(doing), decl_(decl), sm_(sm) {}

// Runs in a crashing process, so it asks the declaration for no more than
// Clang's own PrettyStackTraceDecl does: where it is and what it is called.
void DeclarationTrace::print(llvm::raw_ostream& os) const {
    if (decl_ == nullptr) {
        os << doing_ << '\n';
        return;
    }
    decl_->getLocation().print(os, sm_);
    os << ": " << doing_;
    if (const auto* named = llvm::dyn_cast<clang::NamedDecl>(decl_)) {
        os << " '";
        named->printQualifiedName(os);
        os << '\'';
    } else {
        os << " a " << decl_->getDeclKindName() << " declaration";
    }
    os << '\n';
}

} // namespace beman::specgen::frontend
