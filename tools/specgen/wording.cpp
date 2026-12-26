// tools/specgen/wording.cpp                                 -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// The wording pipeline behind `render` and `generate` (wording.hpp).

#include "driver.hpp"
#include "wording.hpp"

#include <beman/specgen/backend/latex.hpp>
#include <beman/specgen/backend/mpark.hpp>
#include <beman/specgen/backend/org.hpp>
#include <beman/specgen/depfile.hpp>
#include <beman/specgen/diagnostic.hpp>
#include <beman/specgen/diff.hpp>
#include <beman/specgen/inherit.hpp>
#include <beman/specgen/foundation/fold_left_short.hpp>
#include <beman/specgen/foundation/monoid.hpp>
#include <beman/specgen/fragments.hpp>
#include <beman/specgen/ir.hpp>
#include <beman/specgen/ir_json.hpp>
#include <beman/specgen/validate/validate.hpp>

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <expected>
#include <filesystem>
#include <format>
#include <fstream>
#include <ios>
#include <map>
#include <optional>
#include <print>
#include <ranges>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

namespace beman::specgen::driver {

namespace latex = beman::specgen::backend::latex;
namespace mpark = beman::specgen::backend::mpark;
namespace org   = beman::specgen::backend::org;

// The driver's only integer-valued options, parsed once for both commands so a
// mistyped level reads the same from either. std::from_chars rather than
// std::stoi for the reason the parser combinators give (decision
// parser-combinators): what the user typed has to become a diagnostic naming
// the option they typed, never an exception and never a silent zero. The whole
// argument must be consumed -- `3x` is a typo, not a 3 -- and the lower bound
// lives here rather than in wording_option_error because it is a fact about
// headings rather than about any one backend: a top-level section has to *be*
// a heading, and there is no zeroth one.
std::expected<int, std::string> parse_level(std::string_view option, const std::string& text) {
    int value{};
    const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (ec != std::errc{} || end != text.data() + text.size())
        return std::unexpected(std::format("specgen: {} takes a whole number, not '{}'", option, text));
    if (value < 1)
        return std::unexpected(std::format("specgen: {} must be at least 1, not {}", option, value));
    return value;
}

// `--section-number <name>=<number>`: a stable name, and a dotted draft number
// such as 22.10.17.4. Both halves are checked here, so a typo names the option
// and the text, and never reaches the backend as a macro argument.
std::expected<std::pair<std::string, std::string>, std::string> parse_section_number(const std::string& text) {
    const std::size_t equals = text.find('=');
    if (equals == std::string::npos || equals == 0)
        return std::unexpected(std::format("specgen: --section-number takes <stable-name>=<number>, not '{}'", text));
    std::string name   = text.substr(0, equals);
    std::string number = text.substr(equals + 1);
    const auto  digits = [](std::string_view part) {
        return !part.empty() && std::ranges::all_of(part, [](char c) { return c >= '0' && c <= '9'; });
    };
    // An empty number splits into no parts at all, which every part-wise test
    // passes, so it is refused by name (issue #287).
    if (number.empty() || !std::ranges::all_of(std::views::split(std::string_view(number), '.'), [&](auto part) {
            return digits(std::string_view(part.begin(), part.end()));
        }))
        return std::unexpected(std::format(
            "specgen: --section-number '{}': '{}' is not a dotted number such as 22.10.17.4", name, number));
    return std::pair{std::move(name), std::move(number)};
}

// The option combinations that are reported rather than quietly ignored. A
// flag that does nothing is wording the author believes was produced
// differently, which is the mistake these modes exist to prevent making by
// hand. The result is a ready-to-print message; every one of them is a usage
// error, so the caller exits 2.
std::optional<std::string> wording_option_error(const WordingOptions& options) {
    // Every backend design §8 names exists, so this is a plain misspelling.
    if (options.backend != "latex" && options.backend != "mpark" && options.backend != "org")
        return std::format("specgen: unknown backend '{}'; 'latex', 'mpark' and 'org' are available", options.backend);
    if (!options.new_roots.empty() && options.backend == "latex")
        return std::format("specgen: --new-root applies to the mpark and org backends, not '{}'", options.backend);
    // The wording diff's options describe a baseline, so without one they are
    // wording the author believes was diffed.
    if (options.diff_context && !options.has_baseline())
        return std::string(
            "specgen: --diff-context applies with a baseline (--baseline-ir, --baseline-header, --baseline-rev "
            "or --baseline-draft)");
    if (options.inherit_draft && options.baseline_draft)
        return std::string("specgen: --baseline-draft already inherits from the draft; --inherit-draft is for the "
                           "wording without a diff");
    // The edited draft is the whole output: no wording is rendered, diffed,
    // split or validated, so the options that steer those mean nothing here.
    if (options.apply_to_draft) {
        if (options.has_baseline() || options.inherit_draft)
            return std::string("specgen: --apply-to-draft already reads the draft it edits; it takes no baseline "
                               "and no --inherit-draft");
        if (!options.split_dir.empty() || options.validate || options.paper)
            return std::string("specgen: --apply-to-draft writes the draft's source, not wording, so --split, "
                               "--validate and --paper do not apply");
        if (options.output.empty() || options.output == "-")
            return std::string("specgen: --apply-to-draft needs -o, the directory the edited files are written to");
    }
    if (options.baseline_kinds() > 1)
        return std::string("specgen: a run takes one kind of baseline, --baseline-ir, --baseline-header, "
                           "--baseline-rev or --baseline-draft, not several");
    // The two base-level options measure two different things, so each is a
    // usage error where the other one belongs -- and each message names the
    // one that does. Accepting either spelling everywhere would be the flag
    // that collapses the distinction, arriving by the back door; ignoring the
    // wrong one silently would leave an author believing wording was placed
    // under their own headings when it was not, which is what --paper and
    // --new-root are reported for.
    if (options.base_heading_level && options.backend == "latex")
        return std::string("specgen: --base-heading-level applies to the mpark and org backends; "
                           "the latex backend takes --base-section-depth");
    if (options.base_section_depth && options.backend != "latex")
        return std::format("specgen: --base-section-depth applies only to the latex backend, not '{}'; "
                           "that backend takes --base-heading-level",
                           options.backend);
    if (!options.section_numbers.empty() && options.backend != "latex")
        return std::format("specgen: --section-number applies only to the latex backend, not '{}'", options.backend);
    // One number per section: the second of two would otherwise be dropped
    // or win, and either way the author believes something that is not so
    // (issue #287).
    {
        std::vector<std::string_view> names =
            options.section_numbers | std::views::keys |
            std::views::transform([](const std::string& name) { return std::string_view(name); }) |
            std::ranges::to<std::vector>();
        std::ranges::sort(names);
        if (const auto twice = std::ranges::adjacent_find(names); twice != names.end())
            return std::format("specgen: --section-number gives '{}' a number twice", *twice);
    }
    // Markdown stops at six heading levels. The backend saturates *descent*
    // there, because how deep a document nests is the document's business, but
    // a base is the one level the author chose, and a chosen level that did
    // nothing is worth saying out loud rather than clamping. Org has no such
    // limit, so neither does this.
    if (options.base_heading_level && *options.base_heading_level > 6 && options.backend == "mpark")
        return std::format("specgen: --base-heading-level {} is past markdown's deepest heading; "
                           "the mpark backend takes 1 to 6",
                           *options.base_heading_level);
    // --root names one of --split's derived files, so it means nothing without
    // them.
    //
    // --output alongside --split, by contrast, is no longer a contradiction and
    // is deliberately allowed: the whole and the pieces are two views of one
    // render, a paper wants both -- the assembled clause to diff against the
    // draft, and the per-clause fragments to `\input` -- and producing them
    // from one invocation is one parse and one dependency fragment rather than
    // two of each.
    if (!options.root.empty() && options.split_dir.empty())
        return std::string("specgen: --root names a fragment, so it applies only with --split");
    // `-o -` is standard output, spelled out. Beside --split it would put the
    // whole and the manifest in one stream, and the manifest is the only record
    // of where the pieces went.
    if (options.output == "-" && !options.split_dir.empty())
        return std::string("specgen: -o - and --split would both write to standard output; "
                           "name a file for -o, or leave it off to get only the pieces");
    // A dependency fragment whose rule has no target is not a rule. specgen
    // knows the targets when it wrote the files itself; writing to standard
    // output it does not, and guessing is worse than asking -- whether the
    // output was left off or spelled `-o -`.
    if (!options.depfile.empty() && options.split_dir.empty() && options.dep_targets.empty()) {
        if (options.output == "-")
            return std::string("specgen: -o - writes to standard output, which names no file, so --depfile "
                               "needs --dep-target");
        if (options.output.empty())
            return std::string("specgen: --depfile names what this run produced, so it needs -o, --split, "
                               "or --dep-target");
    }
    if (options.warnings_as_errors && !options.validate)
        return std::string("specgen: --warnings-as-errors makes a --validate warning fail the run, so it applies "
                           "only with --validate");
    if (!options.dep_targets.empty() && options.depfile.empty())
        return std::string("specgen: --dep-target names a target in a dependency fragment, so it applies "
                           "only with --depfile");
    return std::nullopt;
}

// `-o -` folded into the spelling every writer already treats as standard
// output, once wording_option_error has read it. Without this a file named `-`
// was written, which is a nuisance to remove from a shell and, under
// --depfile, a target make would look for.
WordingOptions output_dash_is_stdout(WordingOptions options) {
    if (options.output == "-")
        options.output.clear();
    return options;
}

// `--validate`'s one inserted stage, between the document and the render. Off
// by default, so this is the identity on every existing golden — byte identity
// by construction, not by inspection.
// Whether a finding of this severity stops the render: an Error always, and a
// Warning under --warnings-as-errors. A Note never does (issue #285).
bool fails_run(beman::specgen::Severity severity, bool warnings_as_errors) {
    return severity == beman::specgen::Severity::Error ||
           (warnings_as_errors && severity == beman::specgen::Severity::Warning);
}

namespace {

bool any_fails_run(const validate::Diagnostics& findings, bool warnings_as_errors) {
    return std::ranges::any_of(findings, [&](const validate::Diagnostic& finding) {
        return fails_run(finding.severity, warnings_as_errors);
    });
}

std::expected<void, std::string>
validate_document(const ir::Document& document, bool enabled, bool warnings_as_errors) {
    if (!enabled)
        return {};
    const validate::Diagnostics findings = validate::validate(document);
    if (!any_fails_run(findings, warnings_as_errors)) {
        // substrate generic algorithm: effect walk
        // Formatted output, not a fold: nothing is accumulated and nothing is
        // returned, so there is no verb to name here (mirrors the diagnostic
        // print in generate_command below).
        for (const auto& finding : findings)
            std::println(stderr, "specgen: {}", validate::format_diagnostic(finding));
        return {};
    }
    // Every finding, one per line, sharing the same format_diagnostic text the
    // warning branch above prints -- so warning and error wording cannot drift
    // apart. The caller prints this and returns 1; rendering never runs.
    return std::unexpected(findings | std::views::transform([](const validate::Diagnostic& finding) {
                               return std::format("specgen: {}", validate::format_diagnostic(finding));
                           }) |
                           std::views::join_with('\n') | std::ranges::to<std::string>());
}

// The backend seam (decision ir-boundary): one IR, one call, chosen by
// name. Validated by wording_option_error above, so there is no fourth
// case. A free function rather than a detail of emit_wording because the
// paper path below renders fragments of several documents through the same
// options (issue #109), and two spellings of the seam would be two places
// for them to drift apart.
//
// An unset base level is the backend's own default, read off a
// default-constructed Options rather than restated here: the number an
// omitted flag means is documented in the backend's header, and a copy of
// it in the driver would be a second place for it to drift from.
//
// This function is also the only place any path renders, so --split needs
// nothing of its own: a fragment *is* a document (design §8), and it
// therefore starts at the same base a whole render does. The alternative --
// a fragment measuring from its own top-level section -- would make the
// base mean one thing in a document and another in a piece of one.
std::string render_wording(const ir::Document& fragment, const WordingOptions& options) {
    if (options.backend == "mpark")
        return mpark::render_to_string(
            fragment,
            {.base_heading_level = options.base_heading_level.value_or(mpark::Options{}.base_heading_level),
             .paper_mode         = options.paper,
             .new_roots          = options.new_roots});
    if (options.backend == "org")
        return org::render_to_string(
            fragment,
            {.base_heading_level = options.base_heading_level.value_or(org::Options{}.base_heading_level),
             .paper_mode         = options.paper,
             .new_roots          = options.new_roots});
    return latex::render_to_string(
        fragment,
        {.base_section_depth = options.base_section_depth.value_or(latex::Options{}.base_section_depth),
         .paper_mode         = options.paper,
         .section_numbers    = options.section_numbers});
}

// A `--section-number` that names no top-level section of the paper is a
// typo: the number would silently go nowhere, which is the mistake this
// option exists to prevent. Fragments are cut at top-level sections, so the
// documents' own top level is what is looked at.
//
// The paper, not the output (issue #287): the documents are checked as they
// came, before a wording diff drops the sections that did not change. A
// section's number is a fact about the paper, and a build that lists every
// section's would otherwise fail on the day one of them stops changing.
std::optional<std::string> unmatched_section_number(std::span<const ir::Document> documents,
                                                    const WordingOptions&         options) {
    const auto matched = [&](const std::string& name) {
        return std::ranges::any_of(documents, [&](const ir::Document& document) {
            return std::ranges::any_of(document.nodes, [&](const ir::Node& node) {
                const auto* section = std::get_if<ir::Section>(&node);
                return section != nullptr && section->stable_name == name;
            });
        });
    };
    const auto missing =
        std::ranges::find_if(options.section_numbers, [&](const auto& entry) { return !matched(entry.first); });
    if (missing == options.section_numbers.end())
        return std::nullopt;
    return std::format("specgen: --section-number names '{}', which is not a top-level section", missing->first);
}

// The extension is the only part of design §8's fragment-path scheme
// that is a fact about the backend. The stem is the stable name, and
// deriving it is Tier A's (fragments.hpp) — the same split serves all
// three targets, which is why nothing about it lives in a backend.
std::string_view fragment_extension(const WordingOptions& options) {
    return options.backend == "mpark" ? ".md" : options.backend == "org" ? ".org" : ".tex";
}

// The manifest: one path per line. Built whole and printed once (decision
// format-print-output), so a failed write leaves no half-list claiming files
// that are not there.
std::string manifest_text(const Written& paths) {
    return paths | std::views::transform([](const std::string& path) { return std::format("{}\n", path); }) |
           std::views::join | std::ranges::to<std::string>();
}

} // namespace

// The Makefile dependency fragment (depfile.hpp), written last of all -- after
// every output it names is on disk. A `.d` promising files that were never
// written is worse than none: make believes the next build has nothing to do.
//
// A caller that gave no `--depfile` gets no fragment and no error; the option's
// absence is not a failure, and every emit path calls this unconditionally
// rather than each remembering to ask first.
std::expected<void, std::string>
write_depfile(const WordingOptions& options, const Written& written, const std::vector<std::string>& prerequisites) {
    if (options.depfile.empty())
        return {};
    // wording_option_error has already refused the case where neither says
    // anything, so one of the two is non-empty here.
    const Written& targets = options.dep_targets.empty() ? written : options.dep_targets;

    std::ofstream out(options.depfile, std::ios::binary);
    if (!out)
        return std::unexpected(std::format("specgen: cannot write '{}'", options.depfile));
    out << beman::specgen::depfile::format(targets, prerequisites);
    if (!out)
        return std::unexpected(std::format("specgen: cannot write '{}'", options.depfile));
    return {};
}

namespace {

// One rendered string to wherever the caller asked for it: `-o` if it named a
// file, standard output otherwise. Bulk I/O, not formatting -- `{}` on stdout
// and `<<` on the file stream, rather than running a whole rendered document
// back through the format machinery (decision format-print-output's boundary
// rule).
std::expected<Written, std::string> write_whole(const std::string& rendered, const WordingOptions& options) {
    if (options.output.empty()) {
        std::print(stdout, "{}", rendered);
        return Written{};
    }
    std::ofstream out(options.output, std::ios::binary);
    if (!out)
        return std::unexpected(std::format("specgen: cannot write '{}'", options.output));
    out << rendered;
    if (!out)
        return std::unexpected(std::format("specgen: cannot write '{}'", options.output));
    return Written{options.output};
}

// One file per fragment into `--split`'s directory, then the manifest.
//
// Takes the already-split pieces rather than a document, because the two
// callers arrive with different things to say about a failure: one document's
// split can ask for `--root`, while a paper's has to name which of its inputs
// the unnamed fragment came from. Splitting is theirs; writing is the same
// either way.
std::expected<Written, std::string> write_fragments(const std::vector<fragments::Fragment>& pieces,
                                                    const WordingOptions&                   options) {
    std::error_code failed;
    std::filesystem::create_directories(options.split_dir, failed);
    if (failed)
        return std::unexpected(std::format("specgen: cannot create '{}': {}", options.split_dir, failed.message()));

    // The early-stop verb again (decision expected-error-taxonomy): writing a
    // set of files is a sequence that must stop at the first failure, and what
    // it accumulates is the paths in document order, which is the one thing the
    // directory listing loses. The manifest is printed once at the end rather
    // than a line at a time (decision format-print-output), so a failed write
    // leaves no half-list claiming files that are not there.
    return beman::specgen::foundation::fold_left_short(
               pieces,
               Written{},
               [&](Written listing, const fragments::Fragment& fragment) -> std::expected<Written, std::string> {
                   const std::filesystem::path path = std::filesystem::path(options.split_dir) /
                                                      std::format("{}{}", fragment.name, fragment_extension(options));
                   std::ofstream               out(path, std::ios::binary);
                   if (!out)
                       return std::unexpected(std::format("specgen: cannot write '{}'", path.string()));
                   out << render_wording(fragment.document, options);
                   if (!out)
                       return std::unexpected(std::format("specgen: cannot write '{}'", path.string()));
                   listing.push_back(path.generic_string());
                   return listing;
               })
        .transform([](Written paths) {
            std::print(stdout, "{}", manifest_text(paths));
            return paths;
        });
}

// Whether this run writes the whole document at all. `--split` on its own means
// the pieces *are* the output, and printing the whole to standard output beside
// them would bury the manifest that says where they went. Naming `-o` as well
// asks for both, and gets both.
bool wants_whole(const WordingOptions& options) { return options.split_dir.empty() || !options.output.empty(); }

} // namespace

// The back half of the driver: one document in, one file -- or a directory of
// them, or both -- out. `render` arrives here from IR JSON and `generate` from
// a header it has just parsed, and nothing below can tell which, so the
// single-pass wording is byte-identical to the two-pass route by construction
// rather than by comparison.
// The wording diff (docs/plans/wording-diff.md): the current document marked
// with what changed since the baseline, under the context asked for. Runs
// after validation, which is the current document's business alone -- the
// baseline's findings belonged to the run that produced it -- and refuses a
// marked input on either side: a diff of a diff means nothing.
std::expected<ir::Document, std::string>
diffed(const ir::Document& baseline, const ir::Document& current, const WordingOptions& options) {
    if (diff::has_marks(baseline))
        return std::unexpected(std::string("specgen: the baseline already carries change marks; a diff is taken "
                                           "between two unmarked documents"));
    if (diff::has_marks(current))
        return std::unexpected(std::string("specgen: the document already carries change marks, so it cannot be "
                                           "diffed against a baseline"));
    return diff::compare(baseline, current, {.context = options.diff_context.value_or(diff::Context::Changed)});
}

namespace {

// The documents a render actually writes: the diff of each against its
// baseline when there is one, or the documents as they came. `std::nullopt`
// is "as they came", so the common case copies nothing.
std::expected<std::optional<std::vector<ir::Document>>, std::string> diffed_all(
    std::span<const ir::Document> baselines, const std::vector<ir::Document>& current, const WordingOptions& options) {
    if (baselines.empty())
        return std::optional<std::vector<ir::Document>>{};
    return beman::specgen::foundation::fold_left_short(
               std::views::zip(baselines, current),
               std::vector<ir::Document>{},
               [&](std::vector<ir::Document> out,
                   const auto&               pair) -> std::expected<std::vector<ir::Document>, std::string> {
                   const auto& [baseline, document] = pair;
                   return diffed(baseline, document, options).transform([&](ir::Document marked) {
                       out.push_back(std::move(marked));
                       return std::move(out);
                   });
               })
        .transform([](std::vector<ir::Document> marked) { return std::optional{std::move(marked)}; });
}

} // namespace

std::expected<Written, std::string>
emit_wording(const ir::Document& document, const WordingOptions& options, const ir::Document* baseline) {
    // Validate, then diff, then render (decision expected-error-taxonomy): an
    // error-severity finding short-circuits the rest, which is what "aborts the
    // render" means.
    return validate_document(document, options.validate, options.warnings_as_errors)
        .and_then([&]() -> std::expected<std::optional<ir::Document>, std::string> {
            if (baseline == nullptr)
                return std::optional<ir::Document>{};
            return diffed(*baseline, document, options).transform([](ir::Document marked) {
                return std::optional{std::move(marked)};
            });
        })
        .and_then([&](const std::optional<ir::Document>& marked) -> std::expected<Written, std::string> {
            const ir::Document& rendered = marked ? *marked : document;
            if (const auto error = unmatched_section_number(std::span(&document, 1), options))
                return std::unexpected(*error);
            return (wants_whole(options) ? write_whole(render_wording(rendered, options), options)
                                         : std::expected<Written, std::string>{Written{}})
                .and_then([&](Written written) -> std::expected<Written, std::string> {
                    if (options.split_dir.empty())
                        return written;
                    // Validation, if it ran at all, ran over the whole document
                    // above: the roster and the two document-level channels it
                    // reads describe the header, not any one section of it, so
                    // splitting first would ask every rule a narrower question
                    // than the one design §9 poses.
                    const std::expected<std::vector<fragments::Fragment>, fragments::Error> pieces =
                        fragments::split(rendered, {.root = options.root});
                    if (!pieces)
                        return std::unexpected(
                            std::format("specgen: {}{}",
                                        pieces.error().message,
                                        pieces.error().root_unnamed ? "; name it with --root" : ""));
                    return write_fragments(*pieces, options).transform([&](Written written_pieces) {
                        written.append_range(std::move(written_pieces));
                        return std::move(written);
                    });
                });
        });
}

namespace {

// Several documents are one paper (issue #109). Validation runs across all of
// them, against the union of their documented names — a name specified by a
// sibling document is not foreign — and an error in any aborts the render of
// every one: the unit that has to be internally consistent is the paper, so
// nothing is written from an inconsistent one. Each finding is prefixed with
// the input it came from, since a context path alone no longer says which
// document it is about.
//
// The same report-or-abort shape validate_document gives one document:
// warnings are printed here and rendering continues, any error returns every
// finding for the caller to print and renders nothing.
std::expected<void, std::string> validate_paper(const std::vector<std::string>&  labels,
                                                const std::vector<ir::Document>& documents,
                                                bool                             run,
                                                bool                             warnings_as_errors) {
    if (!run)
        return {};

    const auto set_union = beman::specgen::foundation::monoid{
        [](std::set<std::string> a, const std::set<std::string>& b) {
            a.insert(b.begin(), b.end());
            return a;
        },
        std::set<std::string>{},
    };
    const std::set<std::string> paper = beman::specgen::foundation::mconcat_map(
        documents, [](const ir::Document& document) { return validate::documented_names(document); }, set_union);

    struct PaperFindings {
        std::vector<std::string> lines;
        bool                     errors = false;
    };
    const auto findings_monoid = beman::specgen::foundation::monoid{
        [](PaperFindings a, const PaperFindings& b) {
            a.lines.insert(a.lines.end(), b.lines.begin(), b.lines.end());
            a.errors = a.errors || b.errors;
            return a;
        },
        PaperFindings{},
    };
    const PaperFindings findings = beman::specgen::foundation::mconcat_map(
        std::views::zip(labels, documents),
        [&](const auto& pair) {
            const auto& [label, document]           = pair;
            const validate::Diagnostics diagnostics = validate::validate(document, paper);
            return PaperFindings{
                diagnostics | std::views::transform([&](const validate::Diagnostic& finding) {
                    return std::format("specgen: {}: {}", label, validate::format_diagnostic(finding));
                }) | std::ranges::to<std::vector<std::string>>(),
                any_fails_run(diagnostics, warnings_as_errors),
            };
        },
        findings_monoid);

    if (findings.errors)
        return std::unexpected(findings.lines | std::views::join_with('\n') | std::ranges::to<std::string>());
    // substrate generic algorithm: effect walk: formatted output, not a fold — nothing is
    // accumulated and nothing is returned.
    for (const std::string& line : findings.lines)
        std::println(stderr, "{}", line);
    return {};
}

} // namespace

// The back half again, for a paper of several documents. `render` arrives here
// with one `--from-ir` per document and `generate` with one header per
// document, and as with emit_wording nothing below can tell which.
//
// `labels` names each document for a diagnostic — an IR path or a header path —
// and pairs with `documents` and, when it is given at all, with `roots`.
std::expected<Written, std::string> emit_paper(const std::vector<std::string>&  labels,
                                               const std::vector<ir::Document>& current,
                                               const std::vector<std::string>&  roots,
                                               const WordingOptions&            options,
                                               std::span<const ir::Document>    baselines) {
    // Validate the paper as it came; what is then written is each document's
    // diff against its baseline when there is one (docs/plans/wording-diff.md).
    return validate_paper(labels, current, options.validate, options.warnings_as_errors)
        .and_then([&] { return diffed_all(baselines, current, options); })
        .and_then([&](const std::optional<std::vector<ir::Document>>& marked) -> std::expected<Written, std::string> {
            const std::vector<ir::Document>& documents = marked ? *marked : current;
            if (const auto error = unmatched_section_number(current, options))
                return std::unexpected(*error);
            // The whole paper is its documents rendered in order and joined by a blank
            // line. That is the same text `--split` would write, in the same order,
            // with the fragment boundaries left out — which is what makes the assembled
            // clause a thing a paper can diff against the draft rather than a thing
            // some script reassembled and might have reassembled differently.
            const auto write_paper = [&]() -> std::expected<Written, std::string> {
                if (!wants_whole(options))
                    return Written{};
                return write_whole(documents | std::views::transform([&](const ir::Document& document) {
                                       return render_wording(document, options);
                                   }) | std::views::join_with(std::string_view("\n")) |
                                       std::ranges::to<std::string>(),
                                   options);
            };

            // Split every document before writing anything: the fragments land in one
            // --split directory, so two documents deriving the same name would
            // otherwise have the later one silently overwrite the earlier — and a
            // paper's headers routinely share a stable-name prefix, which is exactly
            // the derived root name. Splitting first turns that into a reported
            // collision, and pairs each document with its own --root.
            struct PaperFragment {
                std::string         label;
                fragments::Fragment fragment;
            };
            const auto split_paper = [&]() -> std::expected<std::vector<PaperFragment>, std::string> {
                return beman::specgen::foundation::fold_left_short(
                    std::views::zip(labels, documents, std::views::iota(std::size_t{0})),
                    std::vector<PaperFragment>{},
                    [&](std::vector<PaperFragment> flat,
                        const auto&                triple) -> std::expected<std::vector<PaperFragment>, std::string> {
                        const auto& [label, document, index] = triple;
                        const std::string root               = roots.empty() ? std::string{} : roots[index];
                        return fragments::split(document, {.root = root})
                            .transform_error([&](const fragments::Error& error) {
                                return std::format(
                                    "specgen: {}: {}{}",
                                    label,
                                    error.message,
                                    error.root_unnamed ? "; name it with --root (one per document, in order)" : "");
                            })
                            .transform([&](std::vector<fragments::Fragment> split_pieces) {
                                // substrate generic algorithm: effect walk: append with provenance;
                                // there is no single-range verb that tags each element
                                // with the input it came from while moving it.
                                for (fragments::Fragment& piece : split_pieces)
                                    flat.push_back(PaperFragment{label, std::move(piece)});
                                return std::move(flat);
                            });
                    });
            };

            const auto check_collisions =
                [&](const std::vector<PaperFragment>& pieces) -> std::expected<void, std::string> {
                return beman::specgen::foundation::fold_left_short(
                           pieces,
                           std::map<std::string, std::string>{},
                           [&](std::map<std::string, std::string> seen, const PaperFragment& piece)
                               -> std::expected<std::map<std::string, std::string>, std::string> {
                               const auto [entry, inserted] = seen.emplace(piece.fragment.name, piece.label);
                               if (!inserted)
                                   return std::unexpected(
                                       std::format("specgen: fragment `{}{}` is written by both `{}` and `{}`; "
                                                   "give each document its own --root",
                                                   piece.fragment.name,
                                                   fragment_extension(options),
                                                   entry->second,
                                                   piece.label));
                               return seen;
                           })
                    .transform([](const std::map<std::string, std::string>&) {});
            };

            return write_paper().and_then([&](Written written) -> std::expected<Written, std::string> {
                if (options.split_dir.empty())
                    return written;
                return split_paper()
                    .and_then([&](std::vector<PaperFragment> pieces) -> std::expected<Written, std::string> {
                        return check_collisions(pieces).and_then([&] {
                            // Moved out rather than copied: a paper's documents are
                            // whole headers' worth of IR, and write_fragments needs
                            // only the pieces, not which input each came from.
                            return write_fragments(pieces | std::views::transform([](PaperFragment& piece) {
                                                       return std::move(piece.fragment);
                                                   }) | std::ranges::to<std::vector<fragments::Fragment>>(),
                                                   options);
                        });
                    })
                    .transform([&](Written written_pieces) {
                        written.append_range(std::move(written_pieces));
                        return std::move(written);
                    });
            });
        });
}

// Every IR file named, in order, or the first that fails to read or parse
// (decision expected-error-taxonomy: fold_left_short stops at it and looks at
// no later one). ir::parse_document reports a ParseError; the only adaptation
// this stage needs is to render it in the pipeline's shared message type.
std::expected<std::vector<ir::Document>, std::string> read_documents(const std::vector<std::string>& paths) {
    return beman::specgen::foundation::fold_left_short(
        paths,
        std::vector<ir::Document>{},
        [](std::vector<ir::Document> docs,
           const std::string&        input) -> std::expected<std::vector<ir::Document>, std::string> {
            return read_all_or_fail(input)
                .and_then([&](const std::string& text) {
                    return ir::parse_document(text).transform_error([&](const ir::ParseError& error) {
                        return std::format("{}:{}: error: {}", input, error.offset, error.message);
                    });
                })
                .transform([&](ir::Document document) {
                    docs.push_back(std::move(document));
                    return std::move(docs);
                });
        });
}

// Inherited descriptions (docs/plans/draft-import.md): a declaration marked
// `\asdraft` takes its description from the baseline item it pairs with, so
// each document is resolved against its own baseline before validation and the
// diff, which then see ordinary wording. Without a baseline there is nothing to
// inherit from, which is an error and not a silent absence of wording. Every
// finding is reported, and an error fails the run: wording that quietly lacks
// its description is what the marker exists to prevent.
std::expected<void, std::string> resolve_inherited(std::span<ir::Document>       documents,
                                                   std::span<const ir::Document> baselines,
                                                   std::span<const std::string>  labels,
                                                   bool                          warnings_as_errors) {
    namespace inherit = beman::specgen::inherit;
    if (baselines.empty()) {
        auto waiting = std::views::zip(labels, documents) |
                       std::views::filter([](const auto& pair) { return inherit::has_unresolved(std::get<1>(pair)); });
        if (waiting.empty())
            return {};
        return std::unexpected(std::format("specgen: {}: \\asdraft takes a description from a baseline; "
                                           "name one with --baseline-draft, --baseline-header, --baseline-rev or "
                                           "--baseline-ir",
                                           std::get<0>(*waiting.begin())));
    }
    std::vector<std::string> errors;
    // substrate generic algorithm: effect walk: each document resolves in place against its
    // own baseline, which is a mutation, and every finding is reported.
    for (const auto& [label, document, baseline] : std::views::zip(labels, documents, baselines))
        // substrate generic algorithm: effect walk: the findings of one document, reported.
        for (const inherit::Diagnostic& finding : inherit::resolve(document, baseline)) {
            std::string line = std::format("specgen: {}: {}: {}{}{}",
                                           label,
                                           beman::specgen::severity_label(finding.severity),
                                           finding.where,
                                           finding.where.empty() ? "" : ": ",
                                           finding.message);
            // An error fails the run, and so does a warning under
            // --warnings-as-errors (issue #372); a note about a patched
            // synopsis is the author's to read, like any validation finding.
            if (fails_run(finding.severity, warnings_as_errors))
                errors.push_back(std::move(line));
            else
                std::println(stderr, "{}", line);
        }
    if (errors.empty())
        return {};
    return std::unexpected(errors | std::views::join_with('\n') | std::ranges::to<std::string>());
}

// A baseline implies --paper and replaces its mechanism: the marks the diff
// puts on the document are the paper form, and paper mode's own "every
// top-level node is added" is the empty-baseline case of the same thing
// (docs/plans/wording-diff.md). So with a baseline the flag is accepted,
// redundant, and cleared, lest the backends mark everything added on top of
// the diff.
void settle_baseline(WordingOptions& options) {
    if (options.has_baseline())
        options.paper = false;
}

} // namespace beman::specgen::driver
