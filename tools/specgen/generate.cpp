// tools/specgen/generate.cpp                                -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// `specgen generate`: headers in, wording out, in one pass through the Clang
// front end.

#include "driver.hpp"
#include "wording.hpp"

#include <beman/specgen/backend/draft_edit.hpp>
#include <beman/specgen/baseline_tree.hpp>
#include <beman/specgen/diagnostic.hpp>
#include <beman/specgen/diff.hpp>
#include <beman/specgen/draft_import.hpp>
#include <beman/specgen/foundation/fold_left_short.hpp>
#include <beman/specgen/foundation/traverse.hpp>
#include <beman/specgen/ir.hpp>
#include <beman/specgen/ir_json.hpp>

#include <beman/specgen/frontend/build_failure.hpp>
#include <beman/specgen/frontend/compile_args.hpp>
#include <beman/specgen/frontend/build_document.hpp>
#include <beman/specgen/frontend/smoke_check.hpp>
#include <beman/specgen/frontend/source_file.hpp>

#include <algorithm>
#include <cstdio>
#include <expected>
#include <filesystem>
#include <format>
#include <fstream>
#include <ios>
#include <optional>
#include <print>
#include <ranges>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

namespace beman::specgen::driver {

int generate_command(const std::vector<std::string>& args) {
    // Header in, wording out, in one pass: the front end builds the document
    // and the shared back half renders it without the IR ever leaving this
    // process (decision ir-boundary -- the seam is a boundary in the code, not
    // a file the pipeline has to go through). `--emit-ir` is the other half of
    // that seam made explicit: serialize the document instead, for a consumer
    // that will render it later.
    namespace frontend = beman::specgen::frontend;

    // Everything after the first bare "--" is the clang-argument
    // tail, verbatim, with no further option parsing -- split it off before
    // the loop below ever sees it, so an "-I" meant for Clang is never
    // mistaken for one of this command's own options.
    const auto                     dash_dash = std::ranges::find(args, std::string_view("--"));
    const std::vector<std::string> head(args.begin(), dash_dash);
    const std::vector<std::string> tail(dash_dash == args.end() ? args.end() : dash_dash + 1, args.end());

    // The headers, in the order they were named: one document each, and all of
    // them one paper. The order is the paper's clause order, which is why they
    // accumulate rather than the last one winning.
    std::vector<std::string> headers;
    // --source, each pairing with the header named before it (issue #149):
    // the source files whose member definitions carry that header's markup.
    // One list per header, parallel to `headers`.
    std::vector<std::vector<std::string>> sources;
    // --root, accumulated and pairing with `headers` in order, exactly as
    // `render`'s pairs with --from-ir: with several documents each needs its
    // own root fragment name.
    std::vector<std::string> roots;
    std::string              compile_commands_dir;
    WordingOptions           wording;
    bool                     emit_ir             = false;
    bool                     no_compile_commands = false;
    // --keep-synopsis-comments: a front-end option, so it applies to
    // `--emit-ir` as well as to a render (issue #280).
    bool keep_synopsis_comments = false;
    // --synopsis-parameter-names: a front-end option too (issue #385).
    bool drop_synopsis_parameter_names = false;
    // The first wording-only option seen, for the `--emit-ir` conflict below:
    // naming the one the user actually typed beats listing all five. -o is not
    // one of them -- it names where either mode's single output goes.
    std::string wording_flag;

    // substrate generic algorithm: cursor scan
    // Two facts keep this a loop, not a fold_left_short: the index is
    // load-bearing -- next() advances i from inside the body to consume an
    // option's argument, which is the loop counter itself moving, not a read
    // at another position (CODING_RULES' zip tell) -- and --help is an early
    // *success* exit, which no short-circuit-on-error fold expresses without
    // blending two of the error taxonomy's four rows at one call site
    // (decision expected-error-taxonomy).
    for (std::size_t i = 0; i < head.size(); ++i) {
        const std::string& arg  = head[i];
        auto               next = [&](std::string& dest) {
            if (i + 1 >= head.size()) {
                std::println(stderr, "specgen: {} requires an argument", arg);
                return false;
            }
            dest = head[++i];
            return true;
        };
        // Remembers the first wording-only option, and only the first.
        auto wording_only = [&] {
            if (wording_flag.empty())
                wording_flag = arg;
        };
        if (arg == "-h" || arg == "--help") {
            return usage(stdout, 0);
        } else if (arg == "--emit-ir") {
            emit_ir = true;
        } else if (arg == "-o" || arg == "--output") {
            if (!next(wording.output))
                return 2;
        } else if (arg == "--backend") {
            wording_only();
            if (!next(wording.backend))
                return 2;
        } else if (arg == "--split") {
            wording_only();
            if (!next(wording.split_dir))
                return 2;
        } else if (arg == "--root") {
            wording_only();
            // One root per occurrence, pairing with the headers in order
            // (issue #94's rule again): silently keeping the last of several
            // would leave every earlier document's root fragment unnamed.
            std::string root;
            if (!next(root))
                return 2;
            roots.push_back(std::move(root));
        } else if (arg == "--validate") {
            wording_only();
            wording.validate = true;
        } else if (arg == "--warnings-as-errors") {
            wording_only();
            wording.warnings_as_errors = true;
        } else if (arg == "--paper") {
            wording_only();
            wording.paper = true;
        } else if (arg == "--new-root") {
            wording_only();
            // One root per occurrence (issue #94): `next` fills a string, and
            // the string joins the list rather than replacing it.
            std::string new_root;
            if (!next(new_root))
                return 2;
            wording.new_roots.push_back(std::move(new_root));
        } else if (arg == "--baseline-ir" || arg == "--baseline-header") {
            // Not wording-only: --emit-ir with a baseline emits the marked
            // document (docs/plans/wording-diff.md). One per occurrence,
            // pairing with the headers in order.
            std::string baseline;
            if (!next(baseline))
                return 2;
            (arg == "--baseline-ir" ? wording.baseline_irs : wording.baseline_headers).push_back(std::move(baseline));
        } else if (arg == "--baseline-rev") {
            // One revision for the whole paper: every header's baseline is
            // its own path at that revision, so a second one has nothing to
            // pair with.
            std::string revision;
            if (!next(revision))
                return 2;
            if (wording.baseline_rev) {
                std::println(stderr, "specgen: --baseline-rev names one revision for the run; it was given twice");
                return 2;
            }
            wording.baseline_rev = std::move(revision);
        } else if (arg == "--baseline-draft") {
            // One draft source directory for the whole paper: each header's
            // baseline is its own top-level sections, found by stable name.
            std::string directory;
            if (!next(directory))
                return 2;
            if (wording.baseline_draft) {
                std::println(stderr, "specgen: --baseline-draft names one directory for the run; it was given twice");
                return 2;
            }
            wording.baseline_draft = std::move(directory);
        } else if (arg == "--apply-to-draft") {
            // The draft source directory the paper's changes are made in.
            std::string directory;
            if (!next(directory))
                return 2;
            if (wording.apply_to_draft) {
                std::println(stderr, "specgen: --apply-to-draft names one directory for the run; it was given twice");
                return 2;
            }
            wording_only();
            wording.apply_to_draft = std::move(directory);
        } else if (arg == "--inherit-draft") {
            // Like --baseline-draft, a directory for the whole paper; it only
            // resolves `\asdraft`, so what is rendered is the paper's wording
            // and not a diff.
            std::string directory;
            if (!next(directory))
                return 2;
            if (wording.inherit_draft) {
                std::println(stderr, "specgen: --inherit-draft names one directory for the run; it was given twice");
                return 2;
            }
            wording.inherit_draft = std::move(directory);
        } else if (arg == "--diff-context") {
            std::string text;
            if (!next(text))
                return 2;
            const std::optional<diff::Context> context = diff::context_from_name(text);
            if (!context) {
                std::println(
                    stderr, "specgen: --diff-context takes 'changed', 'all', 'items' or 'decls', not '{}'", text);
                return 2;
            }
            wording.diff_context = *context;
        } else if (arg == "--section-number") {
            wording_only();
            std::string text;
            if (!next(text))
                return 2;
            auto entry = parse_section_number(text);
            if (!entry) {
                std::println(stderr, "{}", entry.error());
                return 2;
            }
            wording.section_numbers.push_back(std::move(*entry));
        } else if (arg == "--base-heading-level" || arg == "--base-section-depth") {
            wording_only();
            // `next` fills a string; the number comes out of the same helper
            // `render` uses, so a mistyped level reads identically from either
            // command rather than from two hand-written conversions.
            std::string text;
            if (!next(text))
                return 2;
            const std::expected<int, std::string> level = parse_level(arg, text);
            if (!level) {
                std::println(stderr, "{}", level.error());
                return 2;
            }
            std::optional<int>& target =
                arg == "--base-heading-level" ? wording.base_heading_level : wording.base_section_depth;
            target = *level;
        } else if (arg == "--depfile") {
            // Not a wording-only option: it describes what this run produced,
            // which --emit-ir produces too (the IR file is as much a build
            // artifact of the header as the wording is).
            if (!next(wording.depfile))
                return 2;
        } else if (arg == "--dep-target") {
            std::string dep_target;
            if (!next(dep_target))
                return 2;
            wording.dep_targets.push_back(std::move(dep_target));
        } else if (arg == "--compile-commands") {
            if (!next(compile_commands_dir))
                return 2;
        } else if (arg == "--no-compile-commands") {
            no_compile_commands = true;
        } else if (arg == "--keep-synopsis-comments") {
            keep_synopsis_comments = true;
        } else if (arg == "--synopsis-parameter-names") {
            std::string value;
            if (!next(value))
                return 2;
            if (value != "keep" && value != "drop") {
                std::println(stderr, "specgen: --synopsis-parameter-names takes 'keep' or 'drop', not '{}'", value);
                return 2;
            }
            drop_synopsis_parameter_names = value == "drop";
        } else if (arg == "--source") {
            std::string source;
            if (!next(source))
                return 2;
            if (headers.empty()) {
                std::println(stderr, "specgen: --source follows the header whose members '{}' defines", source);
                return 2;
            }
            sources.back().push_back(std::move(source));
        } else if (!arg.empty() && arg.front() != '-') {
            headers.push_back(arg);
            sources.emplace_back();
        } else {
            std::println(stderr, "specgen: unknown option '{}'", arg);
            return usage(stderr, 2);
        }
    }

    // --emit-ir stops before the backends, so every option that steers them is
    // reported rather than ignored -- the same rule wording_option_error
    // applies within the wording options themselves.
    if (emit_ir && !wording_flag.empty()) {
        std::println(stderr, "specgen: --emit-ir writes IR, so {} does not apply", wording_flag);
        return 2;
    }
    // One IR document per file is what the format is; there is no envelope for
    // several, and `render --from-ir` takes them one path at a time. A paper's
    // worth of IR is therefore a `generate --emit-ir` per header, which is what
    // the two-stage route has always been -- and is now only needed when the IR
    // itself is wanted, since one `generate` renders the paper directly.
    if (emit_ir && headers.size() > 1) {
        std::println(stderr,
                     "specgen: --emit-ir writes one document, so it takes one header, not {}; "
                     "run it once per header",
                     headers.size());
        return 2;
    }
    // The same pairing `render` requires of --root and --from-ir, for the same
    // reason (issue #94): one per document, in order, or none at all.
    if (headers.size() == 1 && roots.size() > 1) {
        std::println(stderr, "specgen: one header takes one --root, not {}", roots.size());
        return 2;
    }
    if (headers.size() > 1 && !roots.empty() && roots.size() != headers.size()) {
        std::println(stderr,
                     "specgen: --root pairs with the headers in order, so pass one per header or none: "
                     "{} header(s), {} --root(s)",
                     headers.size(),
                     roots.size());
        return 2;
    }
    if (headers.size() > 1 && !roots.empty() && wording.split_dir.empty()) {
        std::println(stderr, "specgen: --root names a fragment, so it applies only with --split");
        return 2;
    }
    // The single-document path reads its root off WordingOptions, exactly as it
    // always has; the paper path pairs below instead.
    if (headers.size() == 1 && roots.size() == 1)
        wording.root = roots.front();
    // A baseline pairs with the headers in order, like --root, and of one kind
    // per run (wording_option_error says so for the mixed case).
    // --baseline-rev and --baseline-draft are one value for the whole paper
    // and pair with nothing.
    const std::size_t baseline_count = wording.baseline_irs.size() + wording.baseline_headers.size();
    if (baseline_count != 0 && baseline_count != headers.size()) {
        std::println(stderr,
                     "specgen: a baseline pairs with the headers in order, so pass one per header or none: "
                     "{} header(s), {} baseline(s)",
                     headers.size(),
                     baseline_count);
        return 2;
    }
    if (headers.empty()) {
        if (emit_ir) {
            std::println(stderr, "specgen: generate --emit-ir requires a header");
            return usage(stderr, 2);
        }
        if (!wording_flag.empty()) {
            std::println(stderr, "specgen: generate requires a header to render wording");
            return usage(stderr, 2);
        }

        // No header and nothing to steer: the link-proving smoke path, on a
        // stock snippet. It answers "is the Clang front end in this binary and
        // does it run", which is the one question the wording path cannot be
        // asked without a header to point it at.
        const frontend::SmokeResult smoke = frontend::smoke_check("int f(int x);");
        if (!smoke.ast_built) {
            std::println(stderr, "specgen: the Clang front end could not parse the input");
            return 1;
        }
        std::println(stderr, "specgen: Clang front end OK; pass a header to generate wording");
        return 0;
    }
    if (const std::optional<std::string> error = wording_option_error(wording)) {
        std::println(stderr, "{}", *error);
        return 2;
    }
    wording = output_dash_is_stdout(std::move(wording));

    // Probing defaults on for the driver -- it is what makes
    // the acid target (which has a root compile_commands.json) parseable
    // at all -- with --no-compile-commands as the escape hatch; a `--`
    // tail or an explicit --compile-commands both take precedence over
    // probing regardless (ParseOptions' own precedence order), so setting
    // this unconditionally is safe. Resolved once here, rather than left
    // to build_document below, so the "which file they came from"
    // diagnostic and the actual parse read the identical answer: passing
    // the resolved args back in as `extra_args` (top precedence) means
    // build_document performs no second filesystem probe.
    const frontend::ParseOptions raw_options{.extra_args                    = tail,
                                             .compile_commands_dir          = compile_commands_dir,
                                             .probe_compile_commands        = !no_compile_commands,
                                             .keep_synopsis_comments        = keep_synopsis_comments,
                                             .drop_synopsis_parameter_names = drop_synopsis_parameter_names};
    // Resolved per header, not once for the paper: a compilation database
    // answers about a file, and two headers of one paper can perfectly well
    // have been compiled with different flags. Papers whose headers share a
    // `--` tail -- every one so far -- get the identical answer each time, so
    // the single-header route through here is unchanged.
    const auto resolve_for = [&](const std::string& header) {
        const frontend::ResolvedArgs resolved = frontend::resolve_extra_args(header, raw_options);
        if (!resolved.source.empty())
            std::println(stderr,
                         "specgen: using compile flags for '{}' from the database entry in '{}'",
                         header,
                         resolved.source);
        return frontend::ParseOptions{.extra_args                    = resolved.args,
                                      .compile_commands_dir          = {},
                                      .probe_compile_commands        = false,
                                      .keep_synopsis_comments        = keep_synopsis_comments,
                                      .drop_synopsis_parameter_names = drop_synopsis_parameter_names};
    };

    // Build, then emit, as one and_then pipeline (decision
    // expected-error-taxonomy). The stages start out with different error
    // types -- the front end reports a BuildFailure, the shared back half a
    // ready-to-print message -- so the build's is transformed into the
    // pipeline's before the chain, and a write failure then reports the way a
    // build failure does. Diagnostics collected along the way are printed but
    // never turn a successful build into a failed one.
    //
    // Every header is parsed before anything is written, for the reason
    // `render` reads every `--from-ir` first: a paper is the unit (issue #109),
    // and half its wording on disk beside a header that would not parse is the
    // state this ordering exists to prevent. traverse, so the scan stops
    // at the first header that fails and parses no later one.
    // A source file is a translation unit of its own, so it is resolved by its
    // own name: its database entry, not the header's, is what compiles it.
    const auto source_files_for = [&](const std::vector<std::string>& of_header) {
        return of_header | std::views::transform([&](const std::string& source) {
                   return frontend::SourceFile{source, resolve_for(source)};
               }) |
               std::ranges::to<std::vector<frontend::SourceFile>>();
    };
    // The baseline documents and the files their parses read, for the
    // dependency fragment. A header baseline is parsed as a document of its
    // own, with the flags that resolve for *its* path, so a baseline checked
    // out elsewhere compiles the way it did there; an IR baseline is read
    // back. Unused when there is no baseline, which is the common case.
    struct Baselines {
        std::vector<ir::Document> documents;
        std::vector<std::string>  sources;
    };
    //
    // A revision baseline (--baseline-rev) checks the headers' repository out
    // at that revision into a scratch tree that lives for this lambda, and
    // parses each header's path there with the header's own flags remapped
    // into the tree, so the baseline's includes are the baseline's. A header
    // the revision lacks is new wording: an empty baseline, which the diff
    // marks as all added, noted on stderr. Nothing of it joins the
    // prerequisites: a revision is immutable, and the scratch tree is gone
    // before any build reads the fragment.
    const auto build_revision_baselines = [&](const std::string& revision) -> std::expected<Baselines, std::string> {
        return baseline_tree::Tree::materialize(revision, headers.front())
            .transform_error([](const std::string& why) { return std::format("specgen: --baseline-rev: {}", why); })
            .and_then([&](baseline_tree::Tree tree) {
                return beman::specgen::foundation::fold_left_short(
                    headers,
                    Baselines{},
                    [&](Baselines acc, const std::string& header) -> std::expected<Baselines, std::string> {
                        // Every header of a paper is in the one repository the
                        // revision names; a header elsewhere has no such
                        // revision.
                        const auto top = baseline_tree::top_level_of(header);
                        if (!top)
                            return std::unexpected(std::format("specgen: --baseline-rev: {}", top.error()));
                        std::error_code ec;
                        if (!std::filesystem::equivalent(*top, tree.top_level(), ec))
                            return std::unexpected(std::format(
                                "specgen: --baseline-rev: '{}' is in a different repository ({}) from '{}' ({})",
                                header,
                                top->string(),
                                headers.front(),
                                tree.top_level().string()));
                        if (!tree.has(header)) {
                            std::println(
                                stderr, "specgen: '{}' does not exist at {}; its wording is new", header, revision);
                            acc.documents.push_back(ir::Document{});
                            return acc;
                        }
                        frontend::ParseOptions options = resolve_for(header);
                        options.extra_args             = tree.remap_args(options.extra_args);
                        return frontend::build_document_with_sources(tree.remap(header), options, {})
                            .transform_error([&](const frontend::BuildFailure& failure) {
                                return std::format("specgen: baseline at {}: {}", revision, failure.message);
                            })
                            .transform([&](frontend::DocumentBuild one) {
                                acc.documents.push_back(std::move(one.result.document));
                                return std::move(acc);
                            });
                    });
            });
    };
    // A draft baseline (--baseline-draft) is read, not parsed: for each
    // header's document, the top-level sections it generates are imported from
    // the draft's LaTeX by stable name. A section the draft lacks is new
    // wording and diffs as all added, noted on stderr. The files read join the
    // prerequisites, since unlike a revision the checkout can change.
    //
    // The importer's own findings that fail the run under
    // --warnings-as-errors: a construct kept as raw LaTeX is a warning, which
    // is something specgen verified like any other (issue #372). Counted and
    // not stopped on, as the headers' findings are: the draft was read, and
    // the wording is written before the run exits 1. An Error is the draft
    // not being readable at all, which does stop it.
    std::size_t draft_failures = 0;
    const auto  build_draft_baselines =
        [&](const std::string&                          directory,
            const std::vector<frontend::DocumentBuild>& built) -> std::expected<Baselines, std::string> {
        return beman::specgen::foundation::fold_left_short(
            built,
            Baselines{},
            [&](Baselines acc, const frontend::DocumentBuild& one) -> std::expected<Baselines, std::string> {
                const std::vector<std::string>           names = one.result.document.nodes |
                                                                 std::views::filter([](const ir::Node& node) {
                                                           return std::holds_alternative<ir::Section>(node);
                                                                 }) |
                                                                 std::views::transform([](const ir::Node& node) {
                                                           return std::get<ir::Section>(node).stable_name;
                                                                 }) |
                                                                 std::ranges::to<std::vector<std::string>>();
                beman::specgen::draft_import::TreeResult imported =
                    beman::specgen::draft_import::import_from_directory(directory, names);
                // substrate generic algorithm: effect walk: formatted output, not a fold.
                for (const auto& diagnostic : imported.diagnostics) {
                    std::println(stderr,
                                 "specgen: {}: {}{}{}",
                                 beman::specgen::severity_label(diagnostic.severity),
                                 diagnostic.section,
                                 diagnostic.section.empty() ? "" : ": ",
                                 diagnostic.message);
                    if (diagnostic.severity == beman::specgen::Severity::Warning && wording.warnings_as_errors)
                        ++draft_failures;
                }
                if (std::ranges::any_of(imported.diagnostics, [](const auto& diagnostic) {
                        return diagnostic.severity == beman::specgen::Severity::Error;
                    }))
                    return std::unexpected(std::format("specgen: --baseline-draft: cannot read '{}'", directory));
                // substrate generic algorithm: effect walk: formatted output, not a fold.
                for (const std::string& name : imported.missing)
                    std::println(
                        stderr, "specgen: '{}' is not in the draft at {}; its wording is new", name, directory);
                acc.documents.push_back(std::move(imported.document));
                acc.sources.append_range(std::move(imported.sources));
                return acc;
            });
    };
    const auto build_baselines =
        [&](const std::vector<frontend::DocumentBuild>& built) -> std::expected<Baselines, std::string> {
        if (wording.baseline_draft)
            return build_draft_baselines(*wording.baseline_draft, built);
        if (!wording.baseline_irs.empty()) {
            return read_documents(wording.baseline_irs).transform([&](std::vector<ir::Document> documents) {
                return Baselines{std::move(documents), wording.baseline_irs};
            });
        }
        if (wording.baseline_rev)
            return build_revision_baselines(*wording.baseline_rev);
        return beman::specgen::foundation::fold_left_short(
            wording.baseline_headers,
            Baselines{},
            [&](Baselines acc, const std::string& header) -> std::expected<Baselines, std::string> {
                return frontend::build_document_with_sources(header, resolve_for(header), {})
                    .transform_error([&](const frontend::BuildFailure& failure) {
                        return std::format("specgen: baseline {}", failure.message);
                    })
                    .transform([&](frontend::DocumentBuild one) {
                        acc.documents.push_back(std::move(one.result.document));
                        acc.sources.append_range(one.sources);
                        return std::move(acc);
                    });
            });
    };

    // The headers' own findings that fail the run: an Error, and a Warning
    // under --warnings-as-errors (issue #350). They do not stop it, since that
    // would withhold the wording and not just the finding; the wording is
    // written and the run then exits 1, as a validation error's would.
    std::size_t build_failures = 0;
    auto        result =
        beman::specgen::foundation::traverse(
            std::views::zip(headers, sources),
            [&](const auto& entry) -> std::expected<frontend::DocumentBuild, std::string> {
                const auto& [header, of_header] = entry;
                return frontend::build_document_with_sources(header, resolve_for(header), source_files_for(of_header))
                    .transform_error([](const frontend::BuildFailure& failure) {
                        return std::format("specgen: {}", failure.message);
                    })
                    .transform([&](frontend::DocumentBuild one) {
                        // substrate generic algorithm: cursor scan
                        // Formatted output, not a fold: nothing is accumulated
                        // and nothing is returned, so there is no verb to name
                        // here.
                        //
                        // `line: severity:`: the location is a line number the
                        // reader can actually find, not a byte offset, and the
                        // severity is each finding's own — notes and errors are
                        // not all printed as the literal word "warning". An
                        // Error here is counted, and fails the run once the
                        // wording is written (`build_failures`). `diagnostic.file` is set only for a finding
                        // in a header the document follows (a `.syn` region's
                        // includes), where the main file's name would be the
                        // wrong one — which is also what already tells a
                        // paper's findings apart, with no per-document prefix
                        // needed.
                        for (const auto& diagnostic : one.result.diagnostics) {
                            std::println(stderr,
                                         "{}:{}: {}: {}",
                                         diagnostic.file.empty() ? header : diagnostic.file,
                                         diagnostic.line,
                                         beman::specgen::severity_label(diagnostic.severity),
                                         diagnostic.message);
                            if (fails_run(diagnostic.severity, wording.warnings_as_errors))
                                ++build_failures;
                        }
                        return one;
                    });
            })
            .and_then([&](std::vector<frontend::DocumentBuild> built) -> std::expected<int, std::string> {
                // The baselines (docs/plans/wording-diff.md): a header parsed
                // through the same front end with its own resolved flags, or a
                // saved IR read back. Their parses' files join the prerequisites
                // below; a baseline is as much what the wording was built from
                // as the header is.
                return build_baselines(built).and_then([&](Baselines baselines) -> std::expected<int, std::string> {
                    const std::vector<ir::Document>& baseline_documents = baselines.documents;
                    settle_baseline(wording);
                    // What `\asdraft` inherits from: the draft named by --inherit-draft,
                    // which renders no diff, or else the baseline, whatever its kind.
                    std::optional<Baselines> inherited;
                    if (const auto& draft_dir =
                            wording.apply_to_draft ? wording.apply_to_draft : wording.inherit_draft;
                        draft_dir) {
                        auto draft = build_draft_baselines(*draft_dir, built);
                        if (!draft)
                            return std::unexpected(draft.error());
                        inherited = std::move(*draft);
                        baselines.sources.append_range(inherited->sources);
                    }
                    const std::vector<ir::Document>& inherit_documents =
                        inherited ? inherited->documents : baseline_documents;
                    {
                        // The documents the headers built, resolved in place; the
                        // vector `built` owns them until the writers below take them.
                        std::vector<ir::Document> parsed = built |
                                                           std::views::transform([](frontend::DocumentBuild& one) {
                                                               return std::move(one.result.document);
                                                           }) |
                                                           std::ranges::to<std::vector<ir::Document>>();
                        // `--emit-ir` with no baseline stops at the seam: the IR keeps the
                        // `\asdraft` marks, and `render --baseline-ir` resolves them.
                        const auto resolved =
                            emit_ir && inherit_documents.empty()
                                ? std::expected<void, std::string>{}
                                : resolve_inherited(parsed, inherit_documents, headers, wording.warnings_as_errors);
                        // The documents go back where they came from.
                        auto documents =
                            built | std::views::transform([](frontend::DocumentBuild& one) -> ir::Document& {
                                return one.result.document;
                            });
                        std::ranges::move(parsed, documents.begin());
                        if (!resolved)
                            return std::unexpected(resolved.error());
                    }
                    // `--emit-ir` stops at the seam (decision ir-boundary): the IR
                    // file is the output, and is as much a build artifact of the
                    // header as the wording is -- so it gets a dependency fragment
                    // on the same terms, which is the first edge of a two-stage
                    // build whose `render --from-ir` step supplies the second. With
                    // a baseline the IR written is the marked document: the diff
                    // itself, which `render --from-ir` then renders with no
                    // baseline of its own.
                    const auto write_ir = [&]() -> std::expected<Written, std::string> {
                        const ir::Document& document = built.front().result.document; // exactly one, enforced above
                        return (baseline_documents.empty() ? std::expected<ir::Document, std::string>{document}
                                                           : diffed(baseline_documents.front(), document, wording))
                            .and_then([&](const ir::Document& emitted) -> std::expected<Written, std::string> {
                                if (wording.output.empty()) {
                                    std::println(stdout, "{}", ir::emit_json(emitted));
                                    return Written{};
                                }
                                std::ofstream out(wording.output, std::ios::binary);
                                if (!out)
                                    return std::unexpected(std::format("specgen: cannot write '{}'", wording.output));
                                out << ir::emit_json(emitted) << '\n';
                                if (!out)
                                    return std::unexpected(std::format("specgen: cannot write '{}'", wording.output));
                                return Written{wording.output};
                            });
                    };

                    // The single pass: the documents go straight to the backends,
                    // through the same two functions `render` uses -- which is what
                    // makes the one-pass wording byte-identical to the two-pass
                    // route by construction rather than by comparison.
                    const auto write_wording = [&]() -> std::expected<Written, std::string> {
                        std::vector<ir::Document> documents = built |
                                                              std::views::transform([](frontend::DocumentBuild& one) {
                                                                  return std::move(one.result.document);
                                                              }) |
                                                              std::ranges::to<std::vector<ir::Document>>();
                        return documents.size() == 1
                                   ? emit_wording(documents.front(),
                                                  wording,
                                                  baseline_documents.empty() ? nullptr : &baseline_documents.front())
                                   : emit_paper(headers, documents, roots, wording, baseline_documents);
                    };

                    // --apply-to-draft: the draft's own files, with the paper's
                    // changes made in place of rendering anything. Each change
                    // that cannot be placed is reported, the rest are written,
                    // and the run fails, as an Error does elsewhere.
                    const auto write_draft_edit = [&]() -> std::expected<Written, std::string> {
                        namespace draft_edit  = beman::specgen::backend::draft_edit;
                        draft_edit::Plan plan = draft_edit::merge(
                            std::views::zip(inherited->documents, built) | std::views::transform([](const auto& pair) {
                                return draft_edit::plan(
                                    std::get<0>(pair), std::get<1>(pair).result.document, read_all);
                            }) |
                            std::ranges::to<std::vector>());
                        // substrate generic algorithm: effect walk: formatted output, not a fold.
                        for (const draft_edit::Finding& finding : plan.findings)
                            std::println(stderr,
                                         "specgen: {}: {}: {}",
                                         beman::specgen::severity_label(finding.severity),
                                         finding.where,
                                         finding.message);
                        std::error_code failed;
                        std::filesystem::create_directories(wording.output, failed);
                        if (failed)
                            return std::unexpected(
                                std::format("specgen: cannot create '{}': {}", wording.output, failed.message()));
                        return beman::specgen::foundation::fold_left_short(
                                   plan.files,
                                   Written{},
                                   [&](Written                      acc,
                                       const draft_edit::FileEdits& file) -> std::expected<Written, std::string> {
                                       const std::string target = (std::filesystem::path(wording.output) /
                                                                   std::filesystem::path(file.file).filename())
                                                                      .string();
                                       return read_all_or_fail(file.file)
                                           .and_then([&](const std::string& text) {
                                               return draft_edit::apply(text, file.edits)
                                                   .transform_error([&](const std::string& why) {
                                                       return std::format("specgen: {}: {}", file.file, why);
                                                   });
                                           })
                                           .and_then(
                                               [&](const std::string& edited) -> std::expected<Written, std::string> {
                                                   std::ofstream out(target, std::ios::binary);
                                                   out << edited;
                                                   if (!out)
                                                       return std::unexpected(
                                                           std::format("specgen: cannot write '{}'", target));
                                                   std::println(stderr,
                                                                "specgen: {}: {} edit{}",
                                                                target,
                                                                file.edits.size(),
                                                                file.edits.size() == 1 ? "" : "s");
                                                   acc.push_back(target);
                                                   return std::move(acc);
                                               });
                                   })
                            .and_then([&](Written written) -> std::expected<Written, std::string> {
                                const auto errors = std::ranges::count_if(plan.findings, [](const auto& finding) {
                                    return finding.severity == beman::specgen::Severity::Error;
                                });
                                if (errors > 0)
                                    return std::unexpected(std::format(
                                        "specgen: --apply-to-draft: {} change{} could not be placed in the draft's "
                                        "source; the rest are written",
                                        errors,
                                        errors == 1 ? "" : "s"));
                                return written;
                            });
                    };

                    return (emit_ir                  ? write_ir()
                            : wording.apply_to_draft ? write_draft_edit()
                                                     : write_wording())
                        .and_then([&](const Written& written) -> std::expected<int, std::string> {
                            // Every file every parse read, which is what the output
                            // is a build artifact of -- the baselines' included.
                            // Sorted and deduplicated across the paper: two headers
                            // of one paper routinely include the same third one, and
                            // make has no use for hearing so twice.
                            std::vector<std::string> prerequisites =
                                built | std::views::transform(&frontend::DocumentBuild::sources) | std::views::join |
                                std::ranges::to<std::vector<std::string>>();
                            prerequisites.append_range(baselines.sources);
                            std::ranges::sort(prerequisites);
                            const auto duplicates = std::ranges::unique(prerequisites);
                            prerequisites.erase(duplicates.begin(), duplicates.end());
                            return write_depfile(wording, written, prerequisites).transform([] { return 0; });
                        });
                });
            });

    if (!result) {
        std::println(stderr, "{}", result.error());
        return 1;
    }
    if (*result != 0)
        return *result;
    if (build_failures > 0)
        std::println(stderr,
                     "specgen: {} finding{} in the documented header{} fail{} the run; the output is written",
                     build_failures,
                     build_failures == 1 ? "" : "s",
                     headers.size() == 1 ? "" : "s",
                     build_failures == 1 ? "s" : "");
    if (draft_failures > 0)
        std::println(stderr,
                     "specgen: {} warning{} from reading the draft fail{} the run under --warnings-as-errors; "
                     "the output is written",
                     draft_failures,
                     draft_failures == 1 ? "" : "s",
                     draft_failures == 1 ? "s" : "");
    return build_failures > 0 || draft_failures > 0 ? 1 : 0;
}

} // namespace beman::specgen::driver
