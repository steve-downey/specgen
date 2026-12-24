// tools/specgen/render.cpp                                  -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// `specgen render`: IR JSON in, wording fragments out. Runs no compiler
// (decision clang-free-render-mode).

#include "driver.hpp"
#include "wording.hpp"

#include <beman/specgen/diff.hpp>
#include <beman/specgen/foundation/fold_left_short.hpp>

#include <algorithm>
#include <cstdio>
#include <expected>
#include <format>
#include <optional>
#include <print>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

namespace beman::specgen::driver {

namespace {

// `render`'s options, as the accumulator of the fold below. `awaiting` is the
// spelling of the option whose value the *next* argument supplies — what an
// index loop would express by stepping `i` past it — kept as the
// spelling rather than an enum so the "requires an argument" message can name
// the option the user actually typed.
struct RenderOptions {
    // --from-ir, accumulated: the flag repeats, once per document of the
    // paper being rendered, and validation then runs across their union of
    // documented names (issue #109).
    std::vector<std::string> inputs;
    // --root, accumulated for the same reason: with several documents each
    // needs its own root fragment name, so the flag pairs with --from-ir in
    // order. Kept beside `inputs` rather than in WordingOptions because the
    // pairing is this command's to resolve; emit_wording still sees one root.
    std::vector<std::string> roots;
    WordingOptions           wording;
    std::string              awaiting;
};

// Why an option scan stopped early. Every stop in `render` is an error; the
// flag only chooses whether the usage text follows the message.
struct OptionError {
    std::string message;
    bool        show_usage = false;
};

// One step of the scan (decision expected-error-taxonomy: the fold's effectful step function).
std::expected<RenderOptions, OptionError> render_option(RenderOptions opts, const std::string& arg) {
    if (!opts.awaiting.empty()) {
        // --new-root accumulates instead of replacing, so it is settled here
        // rather than in the reference chain below, which can only name a
        // destination the last spelling of an option overwrites (issue #94).
        if (opts.awaiting == "--new-root") {
            opts.wording.new_roots.push_back(arg);
            opts.awaiting.clear();
            return opts;
        }
        // --from-ir accumulates for the same reason: one occurrence per
        // document of the paper (issue #109), and --root pairs with it in
        // order — silently taking the last of several is the mistake
        // --new-root's history warns about (issue #94).
        if (opts.awaiting == "--from-ir") {
            opts.inputs.push_back(arg);
            opts.awaiting.clear();
            return opts;
        }
        if (opts.awaiting == "--root") {
            opts.roots.push_back(arg);
            opts.awaiting.clear();
            return opts;
        }
        // --baseline-ir accumulates like --from-ir, and pairs with it in order.
        if (opts.awaiting == "--baseline-ir") {
            opts.wording.baseline_irs.push_back(arg);
            opts.awaiting.clear();
            return opts;
        }
        if (opts.awaiting == "--diff-context") {
            const std::optional<diff::Context> context = diff::context_from_name(arg);
            if (!context)
                return std::unexpected(OptionError{
                    std::format("specgen: --diff-context takes 'changed', 'all', 'items' or 'decls', not '{}'", arg)});
            opts.wording.diff_context = *context;
            opts.awaiting.clear();
            return opts;
        }
        // --dep-target accumulates for the same reason --new-root does: one
        // invocation can produce several files, and a rule naming only the last
        // of them would leave the others looking up to date when they are not.
        if (opts.awaiting == "--dep-target") {
            opts.wording.dep_targets.push_back(arg);
            opts.awaiting.clear();
            return opts;
        }
        // The two base-level options are settled here for the same kind of
        // reason: the reference chain below can only name a `std::string&`,
        // and these carry a number, whose failure to be one has to leave the
        // scan rather than assign through it.
        if (opts.awaiting == "--section-number") {
            auto entry = parse_section_number(arg);
            if (!entry)
                return std::unexpected(OptionError{entry.error()});
            opts.wording.section_numbers.push_back(std::move(*entry));
            opts.awaiting.clear();
            return opts;
        }
        if (opts.awaiting == "--base-heading-level" || opts.awaiting == "--base-section-depth") {
            const std::expected<int, std::string> level = parse_level(opts.awaiting, arg);
            if (!level)
                return std::unexpected(OptionError{level.error()});
            std::optional<int>& target = opts.awaiting == "--base-heading-level" ? opts.wording.base_heading_level
                                                                                 : opts.wording.base_section_depth;
            target                     = *level;
            opts.awaiting.clear();
            return opts;
        }
        std::string& dest = opts.awaiting == "--backend"   ? opts.wording.backend
                            : opts.awaiting == "--split"   ? opts.wording.split_dir
                            : opts.awaiting == "--depfile" ? opts.wording.depfile
                                                           : opts.wording.output;
        dest              = arg;
        opts.awaiting.clear();
        return opts;
    }
    if (arg == "--validate") {
        opts.wording.validate = true;
        return opts;
    }
    if (arg == "--warnings-as-errors") {
        opts.wording.warnings_as_errors = true;
        return opts;
    }
    if (arg == "--paper") {
        opts.wording.paper = true;
        return opts;
    }
    if (arg == "--from-ir" || arg == "--backend" || arg == "--split" || arg == "--root" || arg == "--new-root" ||
        arg == "--base-heading-level" || arg == "--base-section-depth" || arg == "--section-number" || arg == "-o" ||
        arg == "--output" || arg == "--depfile" || arg == "--dep-target" || arg == "--baseline-ir" ||
        arg == "--diff-context") {
        opts.awaiting = arg;
        return opts;
    }
    return std::unexpected(OptionError{std::format("specgen: unknown option '{}'", arg), true});
}

} // namespace

int render_command(const std::vector<std::string>& args) {
    // -h/--help is an early *success* exit, so it is answered before the fold
    // rather than inside it. `render_option`'s OptionError deliberately
    // expresses only errors -- "every stop in `render` is an error", as its
    // comment says -- so a help request routed through the scan would come
    // out as `unknown option '--help'` on stderr with exit 2, while the
    // top-level and `generate` spellings print to stdout and exit 0; the
    // examples document advertises all three.
    if (std::ranges::any_of(args, [](const std::string& a) { return a == "-h" || a == "--help"; })) {
        return usage(stdout, 0);
    }

    // The early-stop verb (decision expected-error-taxonomy): an option scan
    // is a sequence that must stop at the first bad argument and look at no
    // later one, which is exactly fold_left_short — not a loop with a
    // `return` buried in its middle.
    const auto options = beman::specgen::foundation::fold_left_short(args, RenderOptions{}, render_option);
    if (!options) {
        std::println(stderr, "{}", options.error().message);
        return options.error().show_usage ? usage(stderr, 2) : 2;
    }
    // An option still awaiting its value when the arguments ran out. Only
    // the final argument can leave the scan in this state, so it is checked
    // once after the fold rather than at every step inside it.
    if (!options->awaiting.empty()) {
        std::println(stderr, "specgen: {} requires an argument", options->awaiting);
        return 2;
    }

    const std::vector<std::string>& inputs  = options->inputs;
    const std::vector<std::string>& roots   = options->roots;
    WordingOptions                  wording = options->wording;

    if (inputs.empty()) {
        std::println(stderr, "specgen: render requires --from-ir");
        return usage(stderr, 2);
    }
    // The pairing constraints live here rather than in wording_option_error,
    // which sees only the wording half: they are facts about how many inputs
    // there are, not about any backend. One input takes at most one --root —
    // silently keeping the last of several is the mistake --new-root's
    // history warns about (issue #94) — and several inputs take none or
    // exactly one each, pairing in order.
    if (inputs.size() == 1 && roots.size() > 1) {
        std::println(stderr, "specgen: one --from-ir takes one --root, not {}", roots.size());
        return 2;
    }
    if (inputs.size() > 1 && !roots.empty() && roots.size() != inputs.size()) {
        std::println(stderr,
                     "specgen: --root pairs with --from-ir in order, so pass one per input or none: "
                     "{} input(s), {} --root(s)",
                     inputs.size(),
                     roots.size());
        return 2;
    }
    // The paper path's own copy of wording_option_error's --root rule, which
    // cannot see these: the single-document path assigns its one root into
    // WordingOptions just below and is checked there, while a paper's roots
    // stay in the list that pairs with the inputs.
    if (inputs.size() > 1 && !roots.empty() && wording.split_dir.empty()) {
        std::println(stderr, "specgen: --root names a fragment, so it applies only with --split");
        return 2;
    }
    // The single-document path reads its root off WordingOptions, exactly as
    // it always has; the paper path pairs below instead.
    if (inputs.size() == 1 && roots.size() == 1)
        wording.root = roots.front();
    if (const std::optional<std::string> error = wording_option_error(wording)) {
        std::println(stderr, "{}", *error);
        return 2;
    }
    wording = output_dash_is_stdout(std::move(wording));

    // Read and parse every input before anything validates or renders: a
    // paper is the unit (issue #109), and half its fragments on disk beside
    // an unreadable other half is the state this ordering exists to prevent.
    // fold_left_short, not a loop: the scan must stop at the first input
    // that fails to read or parse and look at no later one.
    auto documents = read_documents(inputs);
    if (!documents) {
        std::println(stderr, "{}", documents.error());
        return 1;
    }

    // The baselines (docs/plans/wording-diff.md), read the same way and pairing
    // with the inputs in order, like --root.
    if (!wording.baseline_irs.empty() && wording.baseline_irs.size() != inputs.size()) {
        std::println(stderr,
                     "specgen: --baseline-ir pairs with --from-ir in order, so pass one per input or none: "
                     "{} input(s), {} --baseline-ir(s)",
                     inputs.size(),
                     wording.baseline_irs.size());
        return 2;
    }
    const auto baselines = read_documents(wording.baseline_irs);
    if (!baselines) {
        std::println(stderr, "{}", baselines.error());
        return 1;
    }
    settle_baseline(wording);
    if (const auto resolved = resolve_inherited(*documents, *baselines, inputs, wording.warnings_as_errors);
        !resolved) {
        std::println(stderr, "{}", resolved.error());
        return 1;
    }

    // The prerequisites of a render are the IR files it read -- the baselines
    // among them. Modest on its own, and the point: a two-stage build whose
    // `generate --emit-ir` step already wrote a fragment naming the headers now
    // has both edges, and make chains them without either stage knowing about
    // the other. Standard input is not a file: a rule naming `-` sends make
    // looking for one, so it is left out, and a render that read only standard
    // input depends on nothing (issue #145).
    const std::vector<std::string> prerequisites =
        std::views::concat(inputs, wording.baseline_irs) |
        std::views::filter([](const std::string& input) { return input != "-"; }) |
        std::ranges::to<std::vector<std::string>>();

    // One document is exactly the pipeline this command has always been:
    // emit_wording validates and renders it, and the output is byte-identical
    // to what it was before --from-ir learned to repeat.
    if (documents->size() == 1) {
        const auto result =
            emit_wording(documents->front(), wording, baselines->empty() ? nullptr : &baselines->front());
        if (!result) {
            std::println(stderr, "{}", result.error());
            return 1;
        }
        if (const auto failed = write_depfile(wording, *result, prerequisites); !failed) {
            std::println(stderr, "{}", failed.error());
            return 1;
        }
        return 0;
    }

    const auto written = emit_paper(inputs, *documents, roots, wording, *baselines);
    if (!written) {
        std::println(stderr, "{}", written.error());
        return 1;
    }
    if (const auto failed = write_depfile(wording, *written, prerequisites); !failed) {
        std::println(stderr, "{}", failed.error());
        return 1;
    }
    return 0;
}

} // namespace beman::specgen::driver
