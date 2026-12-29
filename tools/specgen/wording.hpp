// tools/specgen/wording.hpp                                 -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// The half of the work `render` and `generate` share: one ir::Document, or the
// several of a paper, turned into wording under one set of options.

#ifndef BEMAN_SPECGEN_TOOLS_SPECGEN_WORDING_HPP
#define BEMAN_SPECGEN_TOOLS_SPECGEN_WORDING_HPP

#include <beman/specgen/diagnostic.hpp>
#include <beman/specgen/diff.hpp>
#include <beman/specgen/ir.hpp>

#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace beman::specgen::driver {

// Everything the driver needs to turn one ir::Document into wording. The IR is
// the boundary between the front end and the backends (decision ir-boundary),
// and a boundary is not a file format: serializing it is what `--emit-ir` is
// for, not something the pipeline needs. So `render`, which reads the document
// from IR JSON, and `generate`, which builds it from a header in this same
// process, share this half of the work — and these options — verbatim.
struct WordingOptions {
    std::string backend = "latex";
    std::string output;
    std::string split_dir;        // --split <dir>
    std::string root;             // --root <name>, with --split
    bool        validate = false; // --validate
    // --warnings-as-errors: a Warning from --validate fails the run as an
    // Error does (issue #285). Notes never do: a Warning reports what the
    // validator verified, a Note what a person has to check.
    bool warnings_as_errors = false;
    bool paper              = false; // --paper
    // --new-root <name> (mpark and org), accumulated: the flag repeats, once per
    // header the paper proposes, and every occurrence adds a root (issue #94).
    std::vector<std::string> new_roots;
    // The wording diff (docs/plans/wording-diff.md): --baseline-ir <file>,
    // accumulated, one per document of the paper and pairing with them in
    // order; --baseline-header <path>, the same for `generate` with a header
    // the front end parses; and --diff-context, how much unchanged wording the
    // result keeps. A baseline implies --paper, and the marks render whether or
    // not it was spelled; it also *replaces* paper mode's own "everything is
    // added", which is the empty-baseline diff, so `paper` is cleared by
    // `settle_baseline` once a baseline is known.
    // --baseline-rev <rev> is the third kind, `generate` only: one revision for
    // the whole paper, each header's baseline being its own path at that
    // revision (baseline_tree.hpp).
    std::vector<std::string>   baseline_irs;
    std::vector<std::string>   baseline_headers;
    std::optional<std::string> baseline_rev;
    // --baseline-draft <dir>: the baseline is the working draft's own wording,
    // read from its LaTeX source directory for the sections the header
    // generates (docs/plans/draft-import.md).
    std::optional<std::string> baseline_draft;
    // --inherit-draft <dir>: `\asdraft` takes its descriptions from the draft's
    // LaTeX in this directory, and the wording is rendered plain, with no
    // diff. The paper's own wording, as --baseline-draft is its diff.
    std::optional<std::string> inherit_draft;
    // --apply-to-draft <dir>: `\asdraft` resolves against the draft in this
    // directory, as for --inherit-draft, and what is written is that draft's
    // source with the paper's changes made in it, one edited copy of each
    // changed file in the directory -o names (draft_edit.hpp).
    std::optional<std::string>   apply_to_draft;
    std::optional<diff::Context> diff_context;

    bool has_baseline() const {
        return !baseline_irs.empty() || !baseline_headers.empty() || baseline_rev.has_value() ||
               baseline_draft.has_value();
    }
    // How many of the baseline kinds were spelled; a run takes one.
    int baseline_kinds() const {
        return int(!baseline_irs.empty()) + int(!baseline_headers.empty()) + int(baseline_rev.has_value()) +
               int(baseline_draft.has_value());
    }
    // Where a top-level section starts, in the two units the backends measure
    // it in: --base-heading-level <n> (mpark and org) and
    // --base-section-depth <n> (latex). Two options rather than one because
    // the fields are two quantities and not one -- `\rSec3` is the *draft's*
    // library split granularity, while a markdown or org base is where a
    // paper's wording sits under the heading that introduces it -- which is
    // what mpark.hpp and org.hpp go out of their way to say. One flag feeding
    // both would collapse exactly that distinction (decision
    // wording-base-level, issue #97).
    //
    // Unset rather than defaulted here: what an unset flag means is the
    // backend's own default, and a copy of that number in the driver would be
    // a second place for it to drift from the header that documents it. See
    // render_document below, which reads it off a default-constructed Options.
    std::optional<int> base_heading_level;
    std::optional<int> base_section_depth;
    // --section-number <stable-name>=<number>, accumulated (latex): the draft
    // number of a top-level section the fragment cannot know (issue #265).
    std::vector<std::pair<std::string, std::string>> section_numbers;
    // --depfile <path>: where to write the Makefile dependency fragment
    // (depfile.hpp), and --dep-target <name>, accumulated, for the targets to
    // name in it instead of the files actually written. The override exists
    // because a build system's notion of what this invocation produces is not
    // always a path specgen passed: a recipe whose real target is a stamp file,
    // or one that renders into a scratch directory and installs afterwards,
    // knows its own target names and specgen cannot.
    std::string              depfile;
    std::vector<std::string> dep_targets;
};

// The files an emit step wrote, in the order it wrote them. Two readers: the
// `--split` manifest on standard output, and `--depfile`'s target list. Empty
// means the wording went to standard output, which is not a file anything can
// depend on.
using Written = std::vector<std::string>;

// --- reading an option's value ------------------------------------------------

std::expected<int, std::string> parse_level(std::string_view option, const std::string& text);
std::expected<std::pair<std::string, std::string>, std::string> parse_section_number(const std::string& text);

// --- the options as a whole ---------------------------------------------------

// What is wrong with the options taken together, or nothing.
std::optional<std::string> wording_option_error(const WordingOptions& options);
// `-o -` is standard output.
WordingOptions output_dash_is_stdout(WordingOptions options);
// Replaces the baseline options with what they resolve to.
void settle_baseline(WordingOptions& options);

// --- the pipeline -------------------------------------------------------------

// Whether a finding of this severity fails the run.
bool fails_run(beman::specgen::Severity severity, bool warnings_as_errors);
// The documents of the paper, read from IR JSON.
std::expected<std::vector<ir::Document>, std::string> read_documents(const std::vector<std::string>& paths);
// Fills what each document inherits from its baseline.
std::expected<void, std::string> resolve_inherited(std::span<ir::Document>       documents,
                                                   std::span<const ir::Document> baselines,
                                                   std::span<const std::string>  labels,
                                                   bool                          warnings_as_errors);
// `current` marked with what changed from `baseline`.
std::expected<ir::Document, std::string>
diffed(const ir::Document& baseline, const ir::Document& current, const WordingOptions& options);
// One document, or a paper of several, validated, rendered and written; the
// files that were written.
std::expected<Written, std::string>
emit_wording(const ir::Document& document, const WordingOptions& options, const ir::Document* baseline = nullptr);
std::expected<Written, std::string> emit_paper(const std::vector<std::string>&  labels,
                                               const std::vector<ir::Document>& current,
                                               const std::vector<std::string>&  roots,
                                               const WordingOptions&            options,
                                               std::span<const ir::Document>    baselines = {});
// `--depfile`: what the run read, as the prerequisites of what it wrote.
std::expected<void, std::string>
write_depfile(const WordingOptions& options, const Written& written, const std::vector<std::string>& prerequisites);

} // namespace beman::specgen::driver

#endif // BEMAN_SPECGEN_TOOLS_SPECGEN_WORDING_HPP
