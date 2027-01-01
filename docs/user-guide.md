<!-- markdownlint-disable MD013 -->

# specgen user guide

`beman.specgen` generates C++ standard-library specification wording from a
structured header. Its `generate` command parses the header with Clang, reads
the specgen markup attached to the declarations, and renders the wording as
draft LaTeX, mpark/wg21 markdown, or wg21org org.

This guide begins with one small header and then describes the authoring and
paper-integration workflows that have proved useful in `beman.transcode` and
`beman.transpose`. The remaining sections are the reference for the markup and
the commands. The final sections describe the tool's debugging aids, including
its JSON intermediate representation.

## Requirements and build

Every push to `main` publishes a prebuilt binary as a GitHub Release.
PyPI publication is pending; the [cutover checklist](plans/pypi-cutover.md)
records the remaining release and downstream gates. The release archive requires
glibc 2.34 or newer (Ubuntu 22.04, Debian 12, Fedora 35, RHEL 9 and their
derivatives, or later), an x86-64-v2 processor, and, for headers that include
the standard library, the host's `g++`. From the release archive:

```sh
curl -sSL https://github.com/steve-downey/specgen/releases/latest/download/specgen-manylinux_2_34_x86_64.tar.xz | tar -xJ
export PATH="$PWD/$(echo specgen-*-manylinux_2_34_x86_64)/bin:$PATH"
specgen --version
```

`tar -xJ` needs `xz` (`xz-utils` on Debian and Ubuntu).

The remainder of this section concerns building from source. A source build
requires GCC 16 with its C++26 libstdc++, CMake 3.30 or later, `uv`, and the
LLVM/Clang 23.1 development packages. The LLVM version is exact rather than a
minimum, because the Clang C++ API is not stable between releases.

The standard build is:

```sh
uv run cmake --preset gcc-release
uv run cmake --build --preset gcc-release
uv run ctest --preset gcc-release
```

`find_package` requests the version named by `BEMAN_SPECGEN_LLVM_VERSION`
(`23.1` by default), even when a newer LLVM is installed. An installation
outside the normal search path is named with
`-DClang_DIR=<prefix>/lib/cmake/clang`. Moving the pin with
`-DBEMAN_SPECGEN_LLVM_VERSION=<major>.<minor>` is a deliberate porting
operation, not a compatibility promise. There is no build of specgen without
the Clang front end. The repository also provides a Makefile build for daily
work: `make TOOLCHAIN=gcc-16 test`.

The preset build writes the executable to
`build/gcc-release/tools/specgen/specgen`; the Makefile build writes a
configuration-specific executable below `.build/build-gcc-16/tools/specgen/`.
Either may be invoked in place or placed on `PATH`.

`make install` installs the executable as `.install/bin/specgen`, together with
the library, headers, and CMake package, and that is the path the examples
assume. `PREFIX` selects a different prefix. Installing from the preset build
tree requires an explicit `--prefix`, because that tree is configured with
`/usr/local`.

### What `specgen` needs when it runs

`specgen` carries Clang's builtin headers (`<stddef.h>`, `<stdarg.h>`, and the
rest of Clang's resource directory) in `lib/clang/23/include`, beside the
`bin/` directory that holds the executable, and locates them relative to its
own path. The preset build tree and every installation provide that layout;
an executable moved away from it loses those headers.

`specgen` does **not** carry a C++ standard library. A header that includes
nothing, or only Clang's builtin headers, needs nothing further. A header that
includes a standard library header such as `<optional>` is parsed against the
host's libstdc++, located as `clang++` would locate it: in the newest GCC
installation on the machine. This is deliberate. A paper's wording should be
generated against the same standard library that its implementation is built
and tested with. On a machine with several GCC installations, select one in the
`--` argument tail:

```sh
specgen generate header.hpp -- --gcc-install-dir=/usr/lib/gcc/x86_64-linux-gnu/16
specgen generate header.hpp -- --gcc-toolchain=/opt/gcc-16
```

Clang's search covers the distribution's own GCC (under `/usr/lib/gcc`) but not
Red Hat's GCC Toolsets under `/opt/rh`. On a RHEL-family machine whose C++
compiler is a `gcc-toolset-<N>`, name the toolset explicitly, using its own
`g++` to find the directory:

```sh
specgen generate header.hpp -- \
  --gcc-install-dir="$(dirname "$(/opt/rh/gcc-toolset-16/root/usr/bin/g++ -print-libgcc-file-name)")"
```

A release binary is stripped, so a crash report from it shows offsets rather
than function names. The same release's `specgen.debug.xz` asset restores the
names: decompress it and run `llvm-symbolizer --obj=specgen.debug <offset>`.
The report ends with a numbered *Stack dump* naming the declarations specgen
was working on, outermost first, each with its line and column in the header;
the last one is where to start cutting the header down to a reproduction.

## Start with one header

The smallest useful input has a declaration-only class, draft-form `\ref`
group comments in the class body, matching `\rSec` sections, and docblocks on
the out-of-line definitions:

```cpp
namespace demo {

class widget {
  public:
    // \ref{widget.cons}, constructors
    widget();
    explicit widget(int value);

    // \ref{widget.observers}, observers
    bool empty() const;

  private:
    int value_ = 0;
};

// \rSec3[widget.cons]{Constructors}

//! \effects Constructs a `widget` holding no value.
widget::widget() : value_(0) {}

//! \effects Constructs a `widget` holding `value`.
widget::widget(int value) : value_(value) {}

// \rSec3[widget.observers]{Observers}

//! \returns `true` if the widget holds no value, `false` otherwise.
bool widget::empty() const { return value_ == 0; }

} // namespace demo
```

The class body supplies the synopsis, and its `\ref` comments state which
clause describes each member. The definitions supply both the clause order and
the wording attached to each declaration. specgen takes code spelling from the
source tokens; it does not reconstruct an interface by printing the AST. The
header's own namespace is dropped, and each synopsis is enclosed in
`namespace std { … }`, as the draft writes it. A nested namespace that is part
of the interface, such as `views` or a protocol's own, is marked
`//! \specified` on its declaration and then renders as the draft writes one:
a `namespace views { … }` block inside the header synopsis, a
`namespace std::views { … }` enclosure around a class defined in it, and
`views::name` on a function's or variable's item declaration. An unmarked
nested namespace flattens into the one that encloses it, and a qualifier
naming one is reported as a leak, so an implementation `detail` needs no
marker. What it declares does: a class or alias defined there renders as a
public name of the enclosing namespace, so `--validate` reports one that
appears in the output without being `\expos`, `\omit`ted or documented.

Generated item declarations keep each template head on its own line and indent
the declaration beneath it by two spaces. Item declarations and synopses wrap
at 97 columns, the width of a code block on the draft's page, so the wording
breaks its lines where the draft would. An exposition-only declaration is laid
out without its `// exposition only`, which is never split: it follows the `;`
when it fits there, else ends the line that breaks after `=`, as the draft
usually writes it, else takes a line of its own, right-aligned.

The mpark/wg21 PDF uses the draft's page but sets code a size larger, and holds
89 columns between its margins. When a fragment has a code block wider than
that, the `mpark` backend asks for the draft's code size around that fragment:
it opens with a raw-LaTeX block that starts a group and closes with one that
ends it, so the fragment's code blocks are set as the draft sets them and the
rest of the paper is untouched. A fragment whose code fits carries neither.

A paper's own code blocks stay at the framework's size. To set all of them at
the draft's size, put this near the top of the paper:

````markdown
```{=latex}
\RecustomVerbatimEnvironment{Highlighting}{Verbatim}{commandchars=\\\{\},fontsize=\small}
```
````

Either way it is raw LaTeX, so the paper's HTML is unchanged, and code in
running text keeps its size, as it does in the draft.

Render the complete document while editing:

```sh
specgen generate widget.hpp --backend mpark --validate --no-compile-commands
```

The complete checked example is
[`tests/corpus/spec_widget.hpp`](../tests/corpus/spec_widget.hpp). For a real
library, omit `--no-compile-commands` so that specgen uses the library's
compilation database, or supply a fixed argument list after `--` that names its
include and generated-header directories.

## Converting an existing header

A header written the ordinary way defines its members where it declares them.
`specgen header split` restructures it into the shape above: every in-class member function definition moves out of line, after the
class and inside the namespace block that already encloses it, so nothing is
reopened and no free function can silently become a new one. Hidden friends,
`= default` and `= delete` members stay in the class, as the input contract
wants them.

```sh
specgen header split widget.hpp -o widget.split.hpp
specgen header split widget.hpp --in-place
```

`specgen header tidy` does the same and then puts the `\ref` groups of each
class body into the order the Standard's class synopses keep: constructors,
destructor, assignment, swap, iterators, capacity, element access, modifiers,
observers, comparisons. A group is its `// \ref{stable}, title` comment and
the lines under it; it moves whole, and only between the same two access
specifiers. A group whose title is none of those travels with the group above
it. A class is refused, and left as written, when ordering its groups would
change the order of its non-static data members or a preprocessor directive
stands among them. `--validate` notes the same order (the group-order Note),
from the same table. Last, each run of out-of-line member definitions is put
into the order of the declarations in the class body, each definition with the
comment lines directly above it; a `\rSec` section header, or anything else
between two definitions, ends a run, so a definition stays in its section. A
definition with nothing written above it that follows one with a docblock is
of that one's item, as `generate` reads it, and the two move as one.
Before that, where `\rSec` sections follow the class, a definition that sits
under another section than the one its `\ref` group names moves to the end of
its own (written after the last, at the first one's depth, when the class has
sections but none for that group), and the sections are put into the order of the class's groups; a
section no group names travels with the one above it. Before it writes
anything, `tidy` checks that the result declares what the header did: the same
classes with the same bases and the same data members in the same order, and
the same functions with the same types.

`header` is the group of commands that rewrite a header; no other command
writes one, and none in the group reads markup into wording. `header split`
was first released as a separate executable, `split_inline`, which is no
longer installed: `specgen header split` takes the same arguments.

Compile arguments resolve exactly as `specgen generate`'s do: a `--` tail, a
`--compile-commands` directory, or the database found above the header.
Without further options every comment stays with its declaration, which is
the form to run before any specgen markup is written: convert first, then
document the definitions. For a header that already carries `//!` docblocks on
in-class definitions, `--move-comments` carries each docblock to the
definition it documents, places the definition under the `\rSec` section its
`\ref` group names (in a later block of the namespace when that is where the
section is, or in a new one when the section has none), and writes a `// \rSec3[stable]{Title}` header for a group
that has none yet, so `specgen generate` renders the same wording from the
converted header as from the original. Doxygen and plain `//` comments never
move.

What the tool writes takes the `.clang-format` found above the header, as
clang-format would lay it out; the declarations left in the class keep their
bytes, and so does everything when no configuration is found. `--no-format`
leaves the inserted text as copied.

A member the tool will not move is reported on standard error with its line
and left in the class: one spelled through a macro, one inside an `#if` the
class is not inside, one of an unnamed class, or a member template whose own
template head names a member of the class, or names its class when that is a
partial specialization; out of line, that head comes before the qualified
name and is outside the class's scope, and no spelling of it matches the
declaration left in the class. The class's own name in such a head, when the
class is a class template, is written as the class's template-id instead. The
rest of the header is
still converted, and the exit status is then 1. Before writing, the tool
parses its own output again under the same arguments and refuses to write a
result that no longer parses; `--unchecked` writes it anyway for inspection.
The design is in [`docs/plans/split-inline.md`](plans/split-inline.md).

`specgen header conform` compares a header with the working draft and writes
nothing. It takes the draft's `source` directory and the subclauses to read:

```sh
specgen header conform function_ref.hpp --draft ~/draft/source --section func.wrap.ref
```

Each class the header defines is set beside the draft's synopsis of the class
of the same name, found anywhere in those subclauses, and their member
declarations are paired by name and then by how alike they read. A partial
specialization is the class of the same template arguments in its head, and
is named with them: `optional<T&>` is not `optional`. Where the draft's head
holds a placeholder, as `function_ref<R(ArgTypes...) cv noexcept(noex)>` does,
its synopsis is of each specialization of that name the draft has no synopsis
of its own for. A deduction guide pairs
with a deduction guide, and never with a constructor. The report,
on standard error, is one line for each declaration only one of them has and
for each pair that differs in `constexpr`, `explicit`, `noexcept`, `static`,
`friend`, `= default` or `= delete`; a `noexcept` whose operand is a
placeholder in the draft agrees with either. A class with no synopsis in the
subclauses, and a synopsis with no class in the header, is a line too. The
header needs no markup for this: the declarations are read as `generate` reads
them for a synopsis, and a member the draft has in a private part of its class
is looked for among the header's private members too, which a synopsis leaves
out. A private member the draft does not declare is not reported. The exit
status is 0 when nothing is reported.

With `-o <file>` or `--in-place` the command also writes the header, with the
draft's groups in its classes. The draft's synopsis heads its members with
group comments, `// [func.wrap.ref.ctor], constructors and assignment
operators`; each member function the class declares has the group of the
draft's declaration it pairs with, and `// \ref{stable}, title` is written
above the first run of a group's members, over the comment lines directly
above the first of them. A member of a group that stands elsewhere, after
another group has begun, is reported with its line and left where it is. A
group the class already has a heading for is left alone, so a second run
writes nothing new.

It writes `//! \asdraft` as well, directly above the definition outside the
class of each member the draft has an item for, so that `generate
--inherit-draft` gives the member the draft's description. A definition that
has a docblock already is left as it is. A member that is defaulted or deleted
in the class can have no such definition, and takes the marker on its
declaration there. Any other described member with no definition outside the
class is reported with its line and why: it is defined in the class (`header
split` moves it out), or the header does not define it. Nothing else is
written inside a class but the headings.

The draft describes several declarations in one item where they read alike,
`operator->() const` and `operator->()`, and an item of the header's pairs
with one item of the draft's. So the definitions of one item's declarations
are put together, in the item's order, where the first of them stands, with
the marker on the first alone: a definition with nothing above it is of the
item above it. Only a definition whose docblock is the marker and nothing
more is moved.

`generate --inherit-draft` pairs an `\asdraft` item with the draft's inside
the `\rSec` section of the same stable name, so the command writes the draft's
sections too: after the class, a `// \rSecN[stable]{Title}` header for each
subclause the synopsis's groups name and for each subclause that encloses one,
at the draft's depths. A group's header goes above the first of the class's
definitions of its members; a group the class defines nothing of gets an empty
section where the group before it ends; a class with no definition outside it
gets them all after its closing brace. A subclause that encloses the
subclauses of several classes of the header is headed once, above the first of
them. A class that already has a header for
any of those subclauses is left alone, and one whose definitions of a group are
not together is reported and gets none.

A member the header declares and the draft does not is still the author's to
mark: an undocumented definition that follows a marked one joins its item, and
`generate` then finds no item of the draft's with both names. `\omit` or a
docblock of its own settles it.

Only these comment lines are inserted, and nothing is written unless the
result parses and declares what the header did. `header tidy` then orders the
groups and the sections.

`--insert`, with `-o` or `--in-place`, also writes into each class the public
member functions the draft's synopsis declares and the class does not, as the
draft declares them and in the header's own style (its `.clang-format`). Each
goes where the draft has it: after the class's member for the draft's nearest
one before it; or, when that one is in another group, above the first member
the class has of its own group; or, when the class has no member of its group,
after the nearest one before it under a heading of its own. Two kinds are
reported and not written: a declaration the draft does not write in C++ and
does not describe, with what it holds (`see below`, a placeholder such as *cv*
or `noex`, or an exposition-only name), and one the class has nothing to place
by. A defaulted
or deleted member the draft describes is written with its `//! \asdraft`. The result must parse and
declare everything the header did.

Any other member the draft describes also gets a definition: a stub, after the
class and under the `\rSec` section of its group, with `//! \asdraft` above it
and the body `{ std::unreachable(); }`, so that `generate --inherit-draft` has
the draft's description of it and the header says plainly that nothing is
implemented. `#include <utility>` is added where the header lacks it. A member
the draft declares and does not describe is written as a declaration only.

A member the draft describes and does not write in C++ cannot be declared in
the class. It is written after the class instead, in the section of its group,
as a detached item with the declaration as the draft's item has it. It goes
where the draft has it: under the section's `\rSec` header where the draft has
nothing before it there, and otherwise above the first of the definitions of
the items the draft has after it, or at the end of the section. `generate`
keeps a detached item where it is written, ahead of what follows it in the
header.

```cpp
//! \asdraft
//! \verbatim-itemdecl
//! R operator()(ArgTypes... args) const noexcept(@\placeholder{noex}@);
```

`generate --inherit-draft` gives it the draft's description. Declaring the
member in C++ is the author's: the class and the definition under that item's
place. One whose group has no section in the header is reported, with the
section's name, and not written.

Where the draft describes several declarations as one item and one of them is
not C++, the whole item is detached: all its declarations are in the one
`\verbatim-itemdecl`, and those that are C++ are declared in the class with
neither a stub nor a marker, since the item after the class describes them.

A description of the draft's that has no declaration, in a section of one of
the class's groups, is written as a detached item too, with `--insert`:

```cpp
//! \itemdescr
//! \asdraft
```

It goes under the section's `\rSec` header where the draft has no item before
it there, and otherwise above the first of the definitions of the items the
draft has after it, or at the end of the section. A section that already has as
many `\itemdescr` docblocks as the draft has such descriptions up to this one
has it. One whose section the header lacks is reported and not written.

The running prose of those sections, and of the subclauses that enclose them
("The following element applies to all functions in ..."), is written the same
way, a detached `//! \asdraft` for each run of it, in the draft's order among
the section's `\itemdescr` items and definitions. A section has a run already
when it has that many detached prose docblocks, `//! \asdraft` or paragraphs of
the header's own with no element and no marker. Prose of a section the header
lacks is reported, once a section, and not written.

`--reorder`, with `-o` or `--in-place`, puts the member functions of each class
into the order of the draft's synopsis, members within a group included, which
`header tidy`'s table of groups cannot give. A member the draft has under
another access than the header goes first to the end of the first part of the
class with that access, with its comment, and so changes its access. Where the
class has no such part one is written where the draft has it: under the part
of the access before it in the draft's synopsis, or above them all, where
members with no specifier over them get the one that says what they were.

The members between two access specifiers are then ordered among themselves.
A member moves with the comment lines above it; a member the draft lacks goes with the one
above it; the heading of a group goes above the first of its members, and a
blank line stands between groups and nowhere else among what moved, as in the
draft's synopses. A run in which a non-static data member or a
preprocessor directive stands among what would move is reported and left as
written. A member keeps its bytes where it goes, and nothing around it is
re-aligned: run `clang-format` over the header afterwards. The out-of-line
definitions are not moved: `header tidy` puts them in declaration order.

With `--insert` or `--reorder` the report leaves out what writing the header
resolves, so a member they write or put where the draft has it is not listed,
and the exit status follows the report. Without `-o` and `--in-place` the run
is the same and writes nothing: it says what would remain. Without `--insert`
and `--reorder`, and when nothing can be written, the report is of the header
as given.

```text
specgen header conform: function_ref.hpp: function_ref<R(ArgTypes...)>: `template<class F> constexpr function_ref(F&&) noexcept`: the draft has `constexpr` and the header does not
specgen header conform: function_ref.hpp: function_ref<R(ArgTypes...)>: `void reset() noexcept`: the header declares this, and the draft does not
```

`specgen header expand` writes the draft's description where an `\asdraft`
stands for it, for the items a paper is about to change:

```sh
specgen header expand function_ref.hpp --draft ~/draft/source func.wrap.ref.inv --in-place
```

A name is the stable name of a section, for every `\asdraft` item in it and in
its subsections, or the name an item declares (`operator=`); `--all` is every
marked item of the header. An `\itemdescr` item declares no name, so a section
or `--all` selects it. It writes with `-o <file>` or `--in-place`. An item
pairs with the draft's as it does for `generate --inherit-draft`, and the
`//! \asdraft` line of its docblock becomes the description of the draft's
item as docblock markup:

```cpp
//! \effects Equivalent to: `return @\exposid{thunk-ptr}@(@\exposid{bound-entity}@, std::forward<ArgTypes>(args)...);`
//! \verbatim-itemdecl
//! R operator()(ArgTypes... args) const noexcept(@\placeholder{noex}@);
```

The description is the draft's alone: what the header derives for the item,
from a requires-clause say, it derives again. A docblock with markup of its
own beside `\asdraft`, other than an `\itemdescr` above it or a
`\verbatim-itemdecl` after it, is the
author's wording over the draft's, and is reported and left; so is an item the
draft's subclauses have no pair for, and one whose description says nothing.
The class's own description and an `\asdraft-synopsis` are not expanded.

A name the header does not declare, and a placeholder, are written inside
backticks in the draft's own `@...@` escape, which reads back as what the
draft has:

```cpp
//! \effects Equivalent to: `return @\exposid{thunk-ptr}@(@\exposid{bound-entity}@, std::forward<ArgTypes>(args)...);`
```

What a docblock cannot say at all, a macro specgen has no kind for, is reported, in one
line an item with the line of its docblock, and the nearest thing is written:

```text
specgen header expand: function_ref.hpp:74: `R operator()(ArgTypes... args) const noexcept(@\placeholder{noex}@);`: a docblock cannot say all of it, so the nearest thing is written: raw LaTeX
```

The draft's line-break hints are typesetting and are not carried.

Exit status is 0 when every item named was expanded and nothing was reported,
1 when anything is reported, 2 for a usage error.

`specgen header new` writes the skeleton of a header that does not exist yet,
from the draft's synopses:

```sh
specgen header new --draft ~/draft/source --section expected.unexpected \
    --namespace beman::expected -o unexpected.hpp
```

Each class the subclauses have a synopsis of is written in the namespace
given, which is required and is never `std`, with what `header conform
--insert` writes into a class: the public member functions the draft declares
in C++ under the draft's `// \ref` group headings, a definition after the class
for each one a group's subclause describes, with `//! \asdraft` above it and
the body `{ std::unreachable(); }`, and the draft's `// \rSecN` section
headers. The running prose of those sections and each description of the
draft's with no declaration are written there too, as `header conform
--insert` writes them. The class's alias declarations are written too. `generate
--inherit-draft` on the result gives the draft's wording for the members it
describes.

The classes are in the draft's order, but for one that derives from another
written here, which goes after it: the draft has `bad_expected_access<E>`
before the `bad_expected_access<void>` it is derived from. Where a name has a
specialization among them, the template and its specializations are declared
before any class. A class whose synopsis has no groups has one section, the
subclause the synopsis is in, and its definitions are under that; `header
conform` writes that section too.

The draft writes its synopses inside `std`, and so names the rest of the
library bare. Each such name is written `std::`, by Clang's lookup and not
from a list, and the standard headers that declare the names used are
included:

```cpp
#include <initializer_list>
#include <utility>

namespace beman::expected {

template <class E>
class unexpected {
  public:
    // \ref{expected.un.cons}, constructors
    constexpr unexpected(const unexpected&) = default;
    template <class U, class... Args>
    constexpr explicit unexpected(std::in_place_t, std::initializer_list<U>, Args&&...);
```

A class of the library's written here stands in place of its standard header,
so what else that header declares is the author's to declare and not the
library's: a skeleton of `expected` alone leaves `unexpected` as the draft
names it, and says so. It does not compile until `unexpected` is declared;
giving `--section expected.unexpected` as well writes that class with it. The
library's tags are the exception, a class with nothing in it or an object of
one: `nullopt_t`, `nullopt` and `unexpect` are written `std::`, as the header's
class is called with the library's.

```text
specgen header new: `unexpected` is declared by <expected>, which this header writes `expected` of, and is not written here, so it is left without `std::`; the header does not parse until it is declared
```

Each `--section` is a header of its own. With more than one, `-o` names a
directory, made if it is not there, and each header is written in it under
its class's name: the class the section's stable name ends in
(`unexpected.hpp` for [expected.unexpected], `expected.hpp` for [expected]),
or else the first class it holds.

```sh
specgen header new --draft ~/draft/source --section expected.unexpected \
    --section expected --namespace beman::expected -o include/beman/expected
```

A header holds the classes of its subclause that no narrower `--section`
names, so `expected.hpp` above has `bad_expected_access` and both `expected`
and not `unexpected`; and a specialization is in the header of its class
template, whichever section names it. A header that names a class of another
includes it, in the order the sections are given, by its path under the
namespace's names: `#include <beman/expected/unexpected.hpp>` in the namespace
`beman::expected`. `--include-prefix <dir>` gives another directory, and an
empty one the file's name alone, `#include "unexpected.hpp"`. The headers are
written in the one directory whatever the path; to read one that includes
another, give the front end the directory that path is found from (`-- -I
<dir>`). Two headers cannot include each other: where the second names a class
of the first, which includes it, the class is declared there and the pair
reported. A base class cannot be only declared, so the header of a class's
base class is written first and always included.

`--modules` writes a module unit for each header beside it, named for its
module: `beman.expected.unexpected.cppm` is `export module
beman.expected.unexpected;`, with the header included in its global module
fragment and the header's classes exported from the namespace by
using-declarations, so the header is still one to include. A unit imports the
units of the headers its header includes, and `beman.expected.cppm` exports
them all. Module imports cannot go round, so headers that name each other's
classes are one unit, named for each of them, which is reported:

```text
specgen header new: a.hpp and b.hpp name each other's classes, so they are the one module unit `beman.cyc.a_b`
```

A unit is parsed as it is written without its imports, which need the other
units built.

```text
specgen header new: b.hpp names `a`, and a.hpp includes b.hpp, so b.hpp declares `a` and does not include a.hpp
```

Each header is checked as it stands in the directory, with what it includes.
A class named only in a plain comment is not a use. Under `-o -`, and with one
section, all the classes are one header, as before; `-o` naming a file that is
there, when the sections make several headers, is a usage error.

What the draft does not write in C++ is not written as C++. A member with
`see below` or a placeholder in it goes after the class as a detached
`//! \asdraft` / `//! \verbatim-itemdecl` item when the draft describes it (a
description of the draft's with no declaration is a `//! \itemdescr` /
`//! \asdraft` item), and
is reported when it does not. A declaration that is C++ and does not parse in
the class, because it names a type the draft leaves to the implementation or
a member that was not written, is treated the same, with what Clang said of
it:

```text
specgen header new: unexpected: `constexpr void swap(unexpected& other) noexcept(see below)` holds `see below` in the draft, so it is not inserted
specgen header new: unexpected: `friend constexpr void swap(unexpected& x, unexpected& y) noexcept(noexcept(x.swap(y)))` does not parse in the class as it is written here (no member named 'swap' in 'beman::expected::unexpected<E>'), so it is not inserted
```

A class whose head the draft does not write in C++, `function_ref<R(ArgTypes...)
cv noexcept(noex)>`, is reported and not written. Only the members under a
group heading of the synopsis are paired with the draft's items, as for
`header conform`, so a member of a class whose synopsis has no heading for it
is declared and gets no stub. A header written to a file gets an include guard
made of the namespace and the file's name, `BEMAN_EXPECTED_UNEXPECTED_HPP`; one
written to standard output has none.

A section with a description that has no declaration is written whether or not
a class's synopsis names it, as the mutex requirements of
[thread.mutex.requirements.mutex.general] are: its `\rSec` header, and under it
its running prose and descriptions as detached docblocks, in the draft's order.
A section above such a one and with none of its own is written as its header
alone. A section with neither a class nor such a description is not written.
Of several `--section`, one that has no class is a header too when it has such
a description, named for the last part of its stable name.

Exit status is 0 when the header was written and nothing reported, 1 when
anything is reported or nothing could be written, 2 for a usage error.

## The authoring loop

Establish the document structure first and the entities second. This order
prevents the late discovery that clause boundaries and fragment boundaries
disagree:

1. Choose the document root. A single implementation header can be one
   document. An umbrella header can gather the public headers it includes
   inside its `.syn` region; includes outside that region remain
   implementation.
2. Write the `\rSec` outline in paper order. The shallowest sections become
   separate files under `--split`; deeper sections remain nested in their
   parent's fragment.
3. Place `\ref` group headers in class synopses, or use `\at` where source order
   does not express the intended clause.
4. Add docblocks to definitions, and mark every declaration that is deliberately
   not an ordinary specification entity with `\expos`, `\omit`, or `\merge`.
5. Run `generate --validate` frequently. Read standard error as well as the exit
   status: a docblock error is a finding about usable input, so the output is
   still written, and the run then exits with status 1.
6. Inspect all three backends before settling taste-sensitive phrasing. The
   backends share semantics, but tables, code spans, headings, and paragraph
   framing necessarily appear in different syntax.

Derivation is most useful when the implementation already states exactly what
the specification should state. In that case, prefer `\returns-expr`,
`\effects-equiv`, and derived constraints or mandates. Use authored prose when
exposing the body would reveal an implementation strategy, when the
specification is more abstract than the implementation, or when the derived
phrasing expresses the wrong contract.

## Generating wording

`generate` parses the header, builds the document, optionally validates it, and
renders it, all in one process:

```sh
specgen generate header.hpp --validate --backend latex -o wording.tex -- -Iinclude
```

Its options are:

```text
specgen generate <header> [--source <file>...]...
                 [--backend latex|mpark|org]
                 [--validate] [--paper] [--new-root <name>]
                 [--base-heading-level <n>] [--base-section-depth <n>]
                 [--section-number <name>=<number>]...
                 [--split <dir>] [--root <name>]
                 [-o|--output <file>]
                 [--depfile <file>] [--dep-target <name>]
                 [--compile-commands <dir> | --no-compile-commands]
                 [-- <clang arguments>...]
```

The default backend is `latex`. The `mpark` backend emits pandoc markdown for
the mpark/wg21 framework, and the `org` backend emits org for the wg21org
exporter. `-o` and `--output` name the destination; without either, or with
`-o -`, the wording is written to standard output. With no header at all, `generate` parses a stock
snippet as a check that the front end is linked and working, reports the
result on standard error, and produces no wording; rendering options are
rejected in that form.

With any backend, `--paper` marks the complete fragment as added wording. The
mpark backend uses an editing-instruction `::: add` div and numbers the
paragraphs `x`, `x+1`, and so on; the org backend uses `addedblock` around
material outside any clause, `WG21_CHANGE=add` on generated clause roots, and
the same paragraph labels; the `latex` backend uses the draft's own
`addedblock` environment. Under `--split`, each fragment is a document in its
own right, so each carries its own framing and numbers its paragraphs from
`x`. Use `--paper` when the whole fragment is an addition; omit it when the
surrounding paper supplies that framing or when ordinary wording blocks are
wanted. A fragment that is partly new is the wording diff's business, below:
its marks, on nodes, elements, blocks, runs of prose and runs of code, render
in each backend's form of the same vocabulary, and `--paper` is the case where
everything is new.

### Diffing against a baseline

A paper that modifies an existing facility proposes an edit, and `specgen`
renders the edit when it is given the wording's previous revision as a
baseline:

```sh
specgen generate include/beman/example/example.hpp \
  --baseline-header baseline/include/beman/example/example.hpp \
  --backend mpark -o papers/wording/example.md -- -Iinclude
```

The output is the current wording marked with what changed since the
baseline, in each backend's own editing form: mpark's `::: add` and `::: rm`
divs around a section, item, element or paragraph that is new or gone, and
`[...]{.add}` / `[...]{.rm}` spans around the words that changed inside a kept
paragraph, with `@[...]{.add}@` inside code; the draft's `addedblock`,
`removedblock`, `\added` and `\removed` under `latex`; wg21org's
`WG21_CHANGE`, `addedblock`, `removedblock` and `insert:`/`delete:` links under
`org`. A retained paragraph keeps its paragraph number; an added one takes the
`x`, `x+1` literal, as under `--paper`. A baseline implies `--paper`.

The baseline is one of four things, and a run takes one kind:

- `--baseline-rev <rev>` (`generate` only): a git revision of the repository
  the headers live in, named once for the whole paper. `specgen` checks the
  revision out into a scratch tree for the run (through a temporary index, so
  the working tree and the index are not touched) and parses each header's own
  path there, with every `-I` and `-isystem` under the repository remapped into
  the tree, so the baseline's includes are the baseline's. A header the
  revision does not have is new wording: it renders as all added, with a note
  on stderr. `git` must be on the `PATH`, and the revision must be in the
  clone, so a shallow checkout needs the history fetched first.
- `--baseline-draft <dir>` (`generate` only): the C++ working draft's own
  wording. `<dir>` is the draft's `source` directory; for each header, the
  top-level sections it generates are found by stable name among the
  `\rSecN[name]` headings of the `*.tex` files directly in `<dir>` and read
  with the importer described in
  [Reading the working draft's LaTeX](#reading-the-working-drafts-latex). The
  result is a paper's wording diff against the standard itself, with no
  earlier revision of anything to check out. A section the draft does not have
  is new wording and renders as all added, with a note on stderr. The files
  read are prerequisites in a `--depfile`. Specgen records no draft revision:
  the checkout is the paper build's to pin.
- `--baseline-header <path>` (`generate` only): the previous revision of the
  header checked out somewhere, one per document and pairing with the
  documents in order, parsed with the compile flags that resolve for *its*
  path. A header that includes a sibling by a relative path needs the sibling
  there too, which is what `--baseline-rev` arranges.
- `--baseline-ir <file>` (`generate` and `render`): the saved IR of the
  previous revision, from an earlier `--emit-ir`, one per document in order.
  A paper that commits the IR of each published revision can render R1's diff
  against R0 without the pinned toolchain, by the same argument that lets it
  commit fragments.

The one-source workflow, then, is a tag per published revision:

```sh
specgen generate include/beman/example/example.hpp \
  --baseline-rev example-r0 --backend mpark \
  -o papers/wording/example.md -- -Iinclude
specgen generate include/beman/example/example.hpp \
  --backend latex -o draft/example.tex -- -Iinclude
```

The first is R1's wording diff for the paper; the second is the plain render
the draft PR carries. Both come from the header as it is now, and the only
other input is the revision the paper says it supersedes.

`--diff-context` says how much unchanged wording the result keeps. `changed`,
the default, drops a top-level section with no change anywhere in it and keeps
a changed one whole, unchanged paragraphs included: the full subclause as
modified, which is what LWG reads. `all` keeps everything, for a paper that
has to show nothing else moved. `items` goes one step further than `changed`:
inside a changed section, each run of unchanged items collapses to one `[…]`
paragraph, and an unchanged subsection keeps its heading over one `[…]`, so a
reference to it still resolves and the sections after it keep their draft
numbers. `decls` also elides a retained item's unchanged description as one
unnumbered `[…]`, useful when adding `constexpr`, `noexcept` or `[[nodiscard]]`
across an interface. A changed description stays whole; an added or removed
item stays whole, and an item with no description gains no ellipsis.
`generate --emit-ir` with a baseline writes the marked document, so
`render --from-ir` renders the diff later with no baseline of its own; a
document that already carries marks is refused beside a baseline, since a diff
of a diff means nothing.

What the diff matches is structural: sections by stable name, class synopses
by class, items by what they declare (an overload set whose signature changed
is one item with a marked signature; a renamed member is a removal and an
addition), elements by kind, and paragraphs by how many words they share. The
draft PR for the same change is the plain render, without a baseline: the
paper's diff and the PR are the same source, and the diff is the PR's edit
with the baseline's text folded in.

Several headers form one paper, with one document per header; see
[A paper proposing several headers](#a-paper-proposing-several-headers) below.

### Members defined in a source file

A member or namespace-scope function declared in the header and defined in a
`.cpp` carries its markup on that definition, as one defined in the header does. `--source <file>` names
such a source file, and pairs with the header named before it; it may be
repeated:

```sh
specgen generate widget.hpp --source widget.cpp --source widget_io.cpp -o wording.tex
```

Each source file is parsed as a translation unit of its own, with its own
compile flags: its compilation-database entry, or the `--` tail when one is
given. A documented definition in it of a member of a class the header
declares becomes that member's item, placed by the class's `\ref` groups or an
`\at` like any other. Everything a definition in the header supplies is read
from it: its description elements, what its body derives (*Mandates*,
`\effects-equiv`, `\returns-expr`), and its markers, so `\omit` and `\seebelow`
act on the header's synopsis too. The item declaration is still the in-class
declaration's.

A namespace-scope function the header declares works the same way: its item sits
at the position of the declaration in the header, in whatever `\rSec` section
that falls, as if the definition were there.

A documented definition of anything else in a source file produces no wording
and is reported as an error: a function declared only in the source file, a
class, or a member of a class this document does not describe. A definition whose signature matches no declaration is already an
error in C++, so the source file fails to parse, and `generate` stops there
with no output. The dependency fragment `--depfile` writes includes every file
the source files' parses read.

### Fragments

`--split <dir>` writes one file per top-level section and prints an ordered
manifest of the written paths to standard output. File stems are stable names,
and extensions follow the backend: `.tex`, `.md`, or `.org`. Nodes outside every
section go into a root fragment. Its name is normally the longest common dotted
prefix of the section names; `--root <name>` supplies it when it cannot be
derived or must be overridden. `--root` is valid only with `--split`.

`--split` may be combined with `--output`, and the run then writes both views of
the render: the fragments into the directory, and the whole (for a paper, every
document joined in order) into the file. `--split` alone writes only the
fragments, and standard output receives the manifest rather than the wording.
`-o -` beside `--split` is a usage error, since the whole and the manifest
would share standard output.

Splitting does not delete files left by an earlier run. Consumers should
reconcile the output directory against the manifest, in document order.

### Where a top-level section starts

A fragment's sections must sit beneath the heading in the paper that introduces
them, and the correct level depends on how the paper is written. Two options
specify it, one per unit, because the backends do not measure the same
quantity:

- `--base-heading-level <n>` is the markdown or org heading level of a
  top-level section, for the `mpark` and `org` backends. Its default is `2`, the
  level at which the mpark/wg21 examples write their own sections. A paper that
  writes its sections at `##` and introduces the wording with a `##` heading
  requires `3`, so that the generated clauses become children of that heading
  rather than its siblings.
- `--base-section-depth <n>` is the `\rSec` depth of a top-level section, for
  the `latex` backend. Its default is `3`, the library granularity at which the
  draft itself is split.

Each option is rejected, rather than ignored, by the backend that does not
measure in its unit. Both take a whole number of at least 1; under `mpark` the
level may not exceed 6, the deepest markdown heading. The base moves only the
outermost section: nested sections still descend one step at a time from it,
and `--split` starts every fragment at the same base as a whole render.

### Numbering a fragment's top-level sections (latex)

A fragment starts at `\rSec3`, and specgen does not know which subclause of the
draft that is. Inside the draft macros' `wording` environment an unknown number
prints as a `?` glyph, so a heading reads `?.?.0.3` and every `\ref` to it with
it. `--section-number <stable-name>=<number>`, repeatable, gives a top-level
section the number the author knows:

```sh
specgen generate ... --section-number func.wrap.move=22.10.17.4 \
                     --section-number func.wrap.copy=22.10.17.5
```

The latex backend writes the number ahead of that section's `\rSec`:

```latex
\ifdefined\clausenumber\clausenumber{22.10.17.4}\fi
\rSec3[func.wrap.move]{Move-only wrapper}
```

`\clausenumber` is a macro the draft macros (wg21-latex) define: it sets the
chapter, section and subsection counters from the dotted number and redefines
`\thesection` and `\thesubsection` to print them. The `\ifdefined` guard lets a
fragment build against macros that lack it, with the headings unnumbered as
before. Nested sections need nothing more, since the counters carry on from the
top-level number; under `--diff-context items` or `decls` an elided subclause
keeps its heading and so still steps them. A number is only meaningful against
one revision of the draft, so the paper names that revision. The option is
refused under `mpark` and `org`. A name that matches no top-level section of
the paper is an error, and so are an empty number and a second number for one
name. With a wording diff, a section that did not change is left out of the
output and its number is not written; naming it is not an error, so one list of
numbers serves every revision of the paper.

### Proposed stable names in mpark and wg21org papers

The mpark/wg21 framework's `.sref` class looks stable names up in the current
working draft. A paper's newly proposed clauses are not yet there, so leaving
`.sref` on them produces warnings and links to pages that do not exist. Name
each proposed stable-name subtree with `--new-root`:

```sh
specgen generate include/beman/transcode/transcode.hpp --backend mpark \
  --new-root transcode --new-root null.term -- -Iinclude
```

The option applies to the `mpark` and `org` backends, is rejected by `latex`,
and may be repeated. For mpark, it removes `.sref` from each named root and from every stable name
beneath it, whether the name occurs on a heading or in a cross-reference. For
org, it makes references beneath those roots internal `CUSTOM_ID` links;
references to every other stable name link to the current working draft at
`eel.is/c++draft`. This is deliberately narrower than treating every stable
name in a paper as new wording.

### Compilation arguments

Compilation arguments come from one of these sources, in order of precedence:

1. Everything after the first bare `--` is passed to Clang verbatim. An empty
   tail supplies nothing, and the next source applies.
2. `--compile-commands <dir>` reads the header's entry from that directory's
   `compile_commands.json`. When the directory has no database, or the database
   has no entry for the header, no arguments are supplied; the search in the
   next item is not attempted.
3. Otherwise, specgen searches the directories above the header for a
   compilation database.
4. If no source supplies arguments, Clang receives only specgen's own.

specgen always passes `-std=c++2c` ahead of the supplied arguments, so a `-std`
from a database entry or the `--` tail overrides it. `--no-compile-commands` disables only the
search in the third item; it has no effect when an explicit directory or a
nonempty `--` tail already takes precedence. When a database supplies the
flags, specgen reports the selected entry's working directory on standard
error.

### Dependency files

`--depfile <file>` writes a Makefile dependency fragment that names what the
run produced and every non-system file its parse read, with an empty rule per
prerequisite so that a deleted header causes a rebuild rather than an error.
For a paper, the prerequisites of all its documents are merged, sorted, and
listed once. `--dep-target <name>` may be repeated, and replaces the target list; it serves
a build whose real target is a stamp file or an installed copy rather than a
path specgen was given. `--dep-target` is valid only with `--depfile`, and a
run writing its wording to standard output, with no `-o` or with `-o -`, needs
it: standard output is not a file a rule can name.

## Integrating generated fragments into a paper

Both `beman.transcode` and `beman.transpose` treat rendered fragments as build
artifacts with a reviewable source history. The pattern they share is:

1. Keep one script as the only place that invokes specgen. Give it an explicit
   list of document roots, root-fragment names, compiler arguments, backend
   options, and proposed stable-name roots.
2. Render with `--split` and keep the printed manifest. Directory order is not
   document order, and specgen does not remove stale files.
3. Generate into a scratch or staging directory for checks, then compare the
   result against the committed fragments. Reconcile deleted files from the
   manifest rather than from whatever an earlier run left in the output
   directory.
4. Transclude the fragments into the paper in manifest order. Edit the header
   markup, never the rendered files.
5. While the tool is under development, record the specgen revision used. A
   wording difference should be attributable to a changed header, a changed
   generator, or both.

A minimal generation step is:

```sh
specgen generate include/beman/example/example.hpp \
  --backend mpark --validate --paper --new-root example \
  --split papers/wording --root example.syn \
  -- -std=c++2c -Iinclude -I.build/generated/include \
  > papers/wording/example.manifest
```

Committed fragments allow a paper to build without the pinned LLVM toolchain
and make wording changes visible in review. `--depfile` keeps them current: it
names every non-system file the parse read, including headers reached only
through an `#include`, which are precisely the ones a hand-maintained
prerequisite list omits. With the paper's wording declared as a real file
target and the fragment `-include`d, editing a docblock rebuilds the paper, and
editing nothing rebuilds nothing:

```make
papers/wording/transpose.md: $(WORDING_HEADERS)
	specgen generate $(WORDING_HEADERS) ... --depfile papers/.deps/wording.d

-include papers/.deps/*.d
```

A dependency edge establishes only that the output is current, not that it is
correct; regeneration with `--validate` establishes the latter.

### A paper proposing several headers

One header is one specgen document, so a paper proposing several headers is
several documents, and a name specified by one of them is routinely used in the
wording of another. Rendered one header per run, `--validate` would report such
a name as foreign, because the run that uses it does not document it. The paper
is the unit that must be internally consistent, so it is rendered as one. Name
every header on a single `generate`:

```sh
specgen generate include/transpose/apply.hpp include/transpose/grade.hpp \
  --root transpose.applicative.syn --root transpose.grade.syn \
  --backend mpark --validate --paper --split papers/wording \
  -o papers/wording/transpose.md \
  --depfile papers/.deps/wording.d \
  -- -std=c++2c -Iinclude
```

Validation runs across the union of the documents' documented names, every
fragment is written to one `--split` directory, and one manifest lists the
whole paper in order. `--root`, when given at all, is repeated and pairs with
the headers in order. A paper's headers usually require it: documents that
share a stable-name prefix would otherwise derive the same root fragment name,
which specgen reports as a collision rather than allowing one to overwrite the
other.

`-o` beside `--split` requests both views of the render: the pieces, for
`\input`, and the whole, with every document joined in order, for comparison
against the working draft. Both come from one parse, and the whole contains
the pieces in manifest order, so their wording cannot disagree; only the
per-fragment framing described under `--paper` differs. With several headers,
`generate` parses all of them before writing anything and stops at the first
that fails, so a paper is never left half written.

Two document layouts are common:

- A library with one specification-facing header per proposed header can place
  each header's `.syn` fence and clauses in that file, then name every header on
  one specgen run. Give each an explicit `--root` so that their loose synopsis
  nodes cannot collide.
- An umbrella header can place its public component includes inside one
  gathered `.syn` region and its clause outline after the fence. specgen follows
  those includes as part of one document. The implementation can then remain
  divided across ordinary component headers without merging source files for
  the generator.

## Comment forms and document structure

Comment spelling is significant:

- `//!` and `/*! ... */` are specgen docblocks. Their contents are parsed as
  elements and structural markers.
- `///` and `/** ... */` are Doxygen. They are removed from synopses and
  extracted bodies, and are never promoted into specification wording.
- Plain `//` and `/* ... */` comments are ordinary comments. An extracted
  function body keeps them. A synopsis keeps only the ones it recognizes or
  the author marks, as described next.

A synopsis is the specification's text, so a plain comment in a class body is
the implementation's unless it says otherwise:

```cpp
class widget {
  public:
    // \ref{w.cons}, constructors
    // Implementation note: the trivial path is unconstrained on purpose.
    widget();

    // \syn access functions
    bool empty() const; // never throws in practice
    int  size() const;  // \syn see below
};
```

renders

```cpp
class widget {
public:
  // [w.cons], constructors
  widget();

  // access functions
  bool empty() const;
  int size() const; // see below
};
```

- A `// \ref{x}, title` group header is kept.
- A comment whose text starts with `\syn` is kept, without the marker. It is
  an ordinary comment to the compiler, to Doxygen and to clang-format, in the
  manner of `// \ref` and `// \rSec`. It may be on a line of its own, after a
  declaration, or a `/* ... */` comment.
- Every other plain comment is dropped, including one after a declaration on
  its line and one above an `\omit`ted or `\merge`d member.

The same holds at namespace scope inside a gathered header synopsis: `\ref`
group headers and `\syn` comments are kept. Comments that specgen writes
itself, such as `// exposition only` and `// freestanding`, come from markers
and are not affected.

A comment after a declaration on its line does not interfere with the docblock
above that declaration: a member may carry `//! \expos` or `//! \omit` and an
implementation note beside it.

`generate --keep-synopsis-comments` selects the earlier behaviour, in which
every plain comment of a class body stays in the synopsis. A `\syn` comment is
printed without its marker under either setting, so a header can be marked
first and give the option up afterwards.

`generate --synopsis-parameter-names drop` declares a function's parameters
without their names in a synopsis, class or header, as the draft's synopses
mostly do: `constexpr explicit bad_expected_access(E);`, where the item
declaration says `(E e)`. The item declaration keeps the names. A name the
declaration uses again, in a `noexcept` or a requires-clause, stays, since the
declaration would not read without it. The default, `keep`, writes the names
as the header does.

Clang treats an unbroken run of comment lines as one comment, so a plain
line in the same run as a Doxygen line or a docblock, and after it, is removed
with it. A blank line between the two separates them.

A header documented only with Doxygen is valid input and can produce empty
wording. Validation then reports its class members as undocumented. Those
coverage errors are intentional: successful parsing must not silently
reinterpret Doxygen prose as specification. Coverage reads class bodies only,
so a Doxygen-only header with no class validates clean, with empty output.

Draft-form section markers build the document tree:

```cpp
// \rSec3[optional.ctor]{Constructors}
```

The depth determines nesting, the bracketed value is the stable name, and the
braced value is the title. A stable name is spelled as the draft spells its
labels, in lowercase letters, digits and dots; validation warns about any other
character, since the draft's own build rejects it. A numbered draft-style heading that ends in a stable
name, such as `// 22.5.3.3 Destructor[optional.dtor]`, is insufficient because
it states no depth; specgen warns and suggests the `\rSec<depth>[stable]{title}`
form. A title too long for one line may continue on the immediately following
plain `//` lines, which is the shape `clang-format` produces when it wraps a
long marker; the continuation lines are joined into one title with single
spaces. A `{title}` that never closes is reported as a malformed marker.

A title names code in backticks, as prose does, or in the draft's own
`\tcode{...}`; each backend writes either as its code. In LaTeX a backticked
span becomes `\tcode{...}` with its `&` escaped, and outside code `&`, `%` and
`#` are escaped as they are in prose, so a title written
``{Partial specialization `thing<E&>`}`` compiles. mpark and org read `\&` and the draft's other escaped
characters in a title as the characters, inside `\tcode` and out of it.

An exact Doxygen fence closes an ordinary section explicitly:

```cpp
// \rSec2[optional.bad]{Bad optional access}
// ... declarations in the clause ...
/// END [optional.bad]

// declarations here return to the document root
```

The fence is useful for exposition-only helpers written between clauses: under
`--split`, they enter the root fragment instead of the preceding clause's
fragment. The stable name must match the currently open section. A mismatch,
or an END fence when no section is open, is a warning and does not change
placement. Closing a nested section resumes its parent; closing a top-level
section resumes the document root. The same spelling bounds a gathered `.syn`
region, as described below; that fence is consumed by the gatherer.

A header synopsis can also be authored instead of gathered. A `.syn` section
that holds a detached `\verbatim-synopsis` and no declarations is an ordinary
section: the block is its synopsis exactly as written, and the fence closes it
as it would a section of any other name.

```cpp
// \rSec2[expected.syn]{Header `<expected>` synopsis}

//! \verbatim-synopsis
//! namespace std {
//!   // \ref{expected.expected}, class template expected
//!   template<class T, class E> class expected;
//! }

/// END [expected.syn]
```

This is the form for a header whose content is classes: a gathered region
folds each class's whole synopsis into the header synopsis, where the draft
writes a forward declaration there and the class synopsis in the class's own
subclause.

Inside a class, a draft-form group header routes the documented in-class
members that follow it to the section with the matching stable name:

```cpp
// \ref{optional.ctor}, constructors
```

An explicit `\at stable.name` marker on a member overrides this inferred route.

A gathered header synopsis can span files. The declarations of every header
`#include`d **inside** the region are part of the document, in the order in
which their includes appear, so an umbrella header specifies the whole of what
it includes there:

```cpp
// \rSec2[transcode.syn]{Header `<transcode>` synopsis}
#include <beman/transcode/error.hpp>
#include <beman/transcode/concepts.hpp>
/// END [transcode.syn]

#include <beman/transcode/detail/labels.hpp>   // outside: implementation

// \rSec2[transcode.errors]{Error types}
```

An include outside the region remains invisible to the document. A followed
header carries no `\rSec` markers of its own; its clauses are the umbrella's,
after the fence, and its declarations reach them by routing.

Routing within a gathered header synopsis works the same way. A documented
declaration folded into the region contributes its declaration to the synopsis,
and its description goes to the section that `\at` names, or to the section
named by the `\ref` group header above it. With neither, the description is
rendered beside the synopsis, in the section that contains the region; this is
how a range adaptor object receives a clause of its own without leaving the
header synopsis to which it belongs. A route that names no existing section is
a validation error, as it is on a class member.

An in-class member definition is reduced to a declaration in the synopsis,
since a body is never synopsis content, and the member is described in its own
subclause like any other. The same holds for the members of a nested class
shown in its enclosing class's synopsis: a body is reduced to a declaration, an
`\omit`ted member is left out, and a `requires`-clause stated as *Constraints*
is dropped. Declaring members in the class and defining them out
of line remains the recommended style, because the definition's lexical
position determines where its wording is placed, but it is not required for a
clean synopsis.

The docblock of a class or class-template definition describes the *type*. Its
description elements are rendered immediately after the class synopsis, with no
item declaration of their own, which is the shape the draft uses for a class's
general subclause. A paragraph that should open the subclause ahead of the
synopsis is marked off with `\synopsis-here`:

```cpp
//! Subclause \iref{expected.unexpected} describes the class template
//! `unexpected`.
//! \synopsis-here
//! A program that instantiates the definition of `unexpected` for a
//! non-object type is ill-formed.
template <class E>
class unexpected {
```

The leading paragraphs before the marker render before the class synopsis, and
the rest of the docblock after it. The marker ends the paragraph in progress,
comes before the first labelled element, and applies only to a class or
class-template definition. A separate docblock above the class is not a
substitute: a lone docblock before a class is that class's own, however many
blank lines separate them. Where the class's own wording has no synopsis to
stand ahead of, because `\at` routes it elsewhere or the class is folded into
a gathered header synopsis, the opening paragraphs lead that wording. An authored `\mandates` there replaces the paragraph derived
from the class's direct `static_assert`s, under a *Mandates* label. To state
the requirement as the draft often does, in an unlabelled paragraph of its
own words, write that paragraph as leading prose and add `\covers mandates P`
for each derived predicate it covers:

```cpp
//! A program that instantiates the definition of `unexpected` for a
//! non-object type or an array type is ill-formed.
//! \covers mandates is_object_v<E>
//! \covers mandates !is_array_v<E>
template <class E>
class unexpected {
    static_assert(std::is_object_v<E>);
    static_assert(!std::is_array_v<E>);
```

The derived "is ill-formed unless" paragraph is then not rendered, and the
assertions remain the evidence the prose is checked against, as they are for an
authored `\mandates`. A predicate the prose states in a form the validator
reads needs no claim, and one it neither reads nor is told about is a note.
Without a claim the derived paragraph renders as before. A `\at stable.name` on the class
definition routes both that derived paragraph and the class's own description
to the named section, in that order; this is particularly useful for a class
gathered from a component header whose `\rSec` outline is in an umbrella header.
A route to a section that does not exist is a validation error.
`\verbatim-itemdecl` and the `*-equiv` extraction markers are errors on a class
definition: the former has `\verbatim-synopsis` as its class-level
counterpart, and the latter require a function body to extract.

A docblock documents the declaration that follows it. Wording comes from class
and class-template definitions (a synopsis, the class's own description, and
routed members), from documented function *definitions*, from documented
in-class type aliases and static data members, and, at namespace scope, from documented aliases, alias
templates, variables, variable templates, concepts, enumerations, and record
declarations that the header never defines (an undefined class-template primary
renders as its own declaration). A documented enumeration's item declaration is
the enumeration as written, enumerator list included, and its description
states what the enumerators mean. A docblock on any other kind of entity, or on
a namespace-scope function declaration rather than its definition, is reported
as an error, because it would otherwise produce no wording and do so silently.
A function with a linkage specification and an explicit specialization of a
function template are namespace-scope functions like any other.
`extern "C" void f();` keeps its `extern "C"`, in the synopsis and in its
item; a function declared inside a braced `extern "C" { ... }` block is written
without it.
A declaration written with internal linkage, `static` at namespace scope or
inside an unnamed namespace, is not specified at all: nothing outside the
header can name it, so it is left out of the synopsis and gets no item. A
description on one is dropped with a warning. A namespace-scope `constexpr`
variable that is not `inline` also has internal linkage, but it is specified
as written. A `static_assert` at namespace scope is the implementation checking
itself, and the header synopsis leaves it out too; one in a class becomes the
class's *Mandates*.

A `#define` is in the header synopsis when a `//! \specified` docblock is on
the line directly above it; every other macro is the header's own and stays
out. The synopsis writes it outside `namespace std`, in source order, as the
draft writes `#define NULL` in [cstddef.syn], with its replacement as written
and a continued line joined. A macro has no wording, so its docblock says
`\specified` and nothing else, and a marked macro outside a header synopsis
region is reported, since nothing shows it.
In a class body, a member's markup is read from its definition. A docblock on
the declaration of a member defined out of line is reported as an error that
names the definition, as is one on a member whose definition is not in the
translation unit at all, such as one defined in a source file not named with
[`--source`](#members-defined-in-a-source-file). Three kinds of
member have no other place for their markup, so their declarations carry it: a
pure virtual member with no definition, and `= default` and `= delete` members.
Each gets an item declaration, `= 0` or its other tail included, when its
docblock has a description element or `\describe`. A documented static data
member gets an item of its own, as the draft gives
`atomic<T>::is_always_lock_free` one: its declaration, initializer included,
followed by its elements, placed by its class's `\ref` group or an `\at` the
way an in-class alias is. A docblock on a non-static data member, or on an
exposition-only static one, is reported as an error, because such a member has
no item of its own: its declaration is its specification, and its class's
description says what it means. In every one of these places, a docblock holding only markers that act on
the declaration (`\omit`, `\merge`, `\elsewhere`, `\expos`, `\seebelow`,
`\freestanding`) is not an error.

## Description elements

A specgen docblock contains only the elements that apply. The complete element
vocabulary, in canonical output order, is:

```text
\constraints  \mandates    \constantwhen \expects    \hardexpects
\effects      \sync        \ensures      \result     \returns
\throws       \complexity  \remarks      \errors     \recommended
\ctype        \templalias  \implimits    \required   \returntype
\default
```

Six of them are not in [structure.specifications]: `\ctype` (*Type*),
`\templalias` (*Alias template*), `\implimits` (*Implementation limits*),
`\required` (*Required behavior*), `\returntype` (*Return type*) and
`\default` (*Default behavior*). They follow the elements that
[structure.specifications] lists, in that order.

The display labels include *Constant When* for `\constantwhen`, *Preconditions* for `\expects`, *Hardened
preconditions* for `\hardexpects`, *Postconditions* for `\ensures`, and *Error
conditions* for `\errors`, and *Recommended practice* for `\recommended`.
Authored order does not determine output order: an
element out of order produces a note, and the output is put in canonical order.
A duplicated element produces a warning and is retained. An unknown tag is an
error, and its line is kept as prose. Other LaTeX commands with braced or
optional arguments, starred commands, and control symbols continue as prose
when they start a line, just as they do in the middle of one. This also applies
inside lists, tables, notes, and examples.

Prose before the first element tag is an unlabelled description. It may be
the entire description, or lead into labelled requirements. Blank decorated
lines separate its numbered paragraphs. Classes can carry the same prose;
`\at` routes their description independently of the synopsis.

### A description with no declaration

The draft has `itemdescr`s that no `itemdecl` stands before: "The following
element applies to all functions in [indirect.ctor]:" and then its *Throws*, or
the requirements on an expression such as `m.lock()`. A header writes one as a
docblock of its own whose first line is `\itemdescr`, followed by the usual
prose and element tags, or by `\asdraft` to take the draft's:

```cpp
// \rSec3[indirect.ctor]{Constructors}

//! \itemdescr
//! \throws Nothing unless `allocator_traits<Allocator>::allocate` or
//! `allocator_traits<Allocator>::construct` throws.
```

It stands in the section where it is written, among the section's items in the
order of the header, and every backend writes its description with no
declaration block. A blank line under the docblock makes it its own: Clang
would otherwise give a lone comment to the declaration below it, and an
`\itemdescr` directly above a declaration is an error. `\itemdescr` anywhere
but on the first line is an error, and so is any marker beside it but
`\asdraft`, and so is an `\itemdescr` with neither `\asdraft` nor a
description after it. One outside every section is the error that detached prose is.

`\itemdescr` with `\asdraft` takes the draft's description with no declaration
of the same section by order: the first of the header's section is the draft's
first, the second its second, whether or not the header words the first itself.
A header's section that inherits anything and has fewer `\itemdescr` docblocks
than the draft's has descriptions with no declaration is a warning, since the
draft's last ones are in neither:

```text
specgen: spec_itemdescr_short.hpp: warning: section gad.ctor: the baseline has 2 descriptions with no declaration and the header 1; the last one is not inherited
```

Text after a tag begins the element's first paragraph. A blank decorated line
separates paragraphs, and the next tag ends the current element. Backticks mark
code. Use `\iref{stable.name}` outside backticks for a reference in prose; it
may name a standard subclause outside the generated document.

A blank line separates numbered paragraphs. The draft also breaks one numbered
paragraph into several, with no new number. A line holding `\par`, the draft's
own macro, says the next paragraph is such a one:

```cpp
//! \effects Constructs the object.
//! \par
//! This is the second paragraph of the same numbered paragraph.
```

It is needed only between two paragraphs of prose: prose after a list, a code
block, a formula, a table, a note or an example continues its paragraph
already, unless two blank lines say otherwise.

The draft also writes an element's macro with no `\pnum` before it, so the
element has no paragraph number of its own. A `\par` line before the tag says
so:

```cpp
//! Components do not change `errno`.
//! \par
//! \recommended Implementations should not either.
```

Inside backticks, an escape the draft's listings use is the span it stands
for, as it is in a `\codeblock`: `` `@\exposid{val}@.reset()` `` names an
exposition-only member the header does not declare, `` `@\placeholder{T}@&` ``
a placeholder, `` `@\cv{}@ T` `` the *cv* of the draft, and `` `get<@$i$@>(u)` ``
and `` `T@$_i$@` `` mathematics in code: a variable and a subscript. A name the header does
declare needs none: it is marked from the class. An escape specgen has no kind
for stays as written.

Code an escape cannot hold, such as a name beside an `@` that belongs to the
code, or code with a backtick in it, is the draft's own `\tcode{...}`, with the
draft's macros inside and a brace of the code's own written `\{`:

```cpp
//! \returns \tcode{v.\exposid{is-ordered} \&\& 0 @ v.\exposid{value}}.
```

It is read as the importer reads the draft's inline code. A `\tcode` holding a
macro specgen has no kind for is text, and stays as written.

The draft's other prose macros that specgen has a kind for are read outside
backticks too, and each backend writes them in its own form:

| In a docblock | It is |
| --- | --- |
| `\iref{x}` | a reference in parentheses, as the draft prints "(22.10.17)" |
| `\ref{x}` | the same reference, bare: "Within subclause \ref{x}, ..." |
| `\tref{t}` | a reference to a table |
| `\libconcept{c}` | a library concept |
| `\exposconcept{c}` | an exposition-only concept |
| `\placeholder{p}`, `\cv{}` | a placeholder |
| `\tcode{x}` | code, with the draft's macros in it, `\textit{words}` among them |
| `\cvqual{cv2}` | a placeholder for cv-qualifiers |
| `\oldconcept{X}` | a C++17 named requirement, printed "Cpp17X" |
| `\defnoldconcept{X}`, `\oldconceptname{X}` | the same where it is defined, and its bare name, not italic |
| `\newoldconcept{X}`, `\defnnewoldconcept{X}` | a named requirement added after C++17, printed "X" |
| `\exposconceptx{c}{index}` | an exposition-only concept indexed under `index` |
| `\defnadjx{adjective}{noun}{index}` | a term defined here, indexed under `index` |
| `\regrammarterm{x}`, `\locgrammarterm{x}` | a nonterminal of a regular expression's grammar, or of a number format's |
| `\textbf{words}`, `\mbox{words}` | words in bold, and words kept on one line |
| `\mname{LINE}` | the predefined macro `__LINE__` |
| `\verb\|x\|` | characters taken as they are, between any one delimiter |
| `\state{e}{i}` | state `i` of engine `e`, `e` with a subscript |
| `\logop{and}` | a logical operator, in small capitals |
| `\ucode{4dc0}`, `\uname{space}`, `\unicode{0020}{space}` | a Unicode code point, a character's name, and both |
| `\ldots{}`, `\IsoFloatUndated{}`, `\textregistered{}` | an ellipsis, "ISO/IEC 60559", the registered mark |
| `\keyword{k}` | a keyword of the language, named as one: code, and `\keyword{k}` again in draft LaTeX |
| `\range{a}{b}` | the range [a, b); `\crange` is [a, b], `\brange` (a, b], `\orange` (a, b) |
| `\countedrange{p}{n}` | the range p + [0, n) |
| `$...$` | mathematics, as LaTeX; a dollar sign that is text is `\$` |
| `\[ ... \]` | displayed mathematics, as LaTeX |
| ` ``words'' ` | the draft's quotation marks; one backtick opens code, and is text as ``\` `` |
| `\bigoh{x}` | the order of `x`, with the draft's script O |
| `\libheader{x}`, `\libheaderdef{x}`, `\libnoheader{x}` | the header `<x>`; the three differ in the index entry the draft makes |
| `\libheaderref{x}`, `\libdeprheaderref{x}`, `\libheaderrefx{x}{sec}` | the header `<x>` and a reference to its synopsis: [x.syn], [depr.x.syn], or `sec` |
| `\term{x}`, `\defn{x}`, `\Fundescx{X}` | a term, italic; backticks inside mark code |
| `\grammarterm{x}`, `\fmtgrammarterm{x}` | a nonterminal of the grammar, or of a format string's |
| `\defnx{words}{index}` | a term defined here and indexed under `index` |
| `\defnadj{adjective}{noun}` | a term defined here, "adjective noun", indexed under its noun |
| `\textit{words}` | words only set in italics: a variable of the prose, or a word stressed |
| `\impldef{index}`, `\ntbs{}`, `\ntmbs{}` | "implementation-defined", "NTBS", "NTMBS" |
| `\Cpp{}` | "C++" |
| `\xrefc{7.24.6}` | a reference to ISO C, "See also: ISO C, 7.24.6" |
| `\supercite{key}` | a citation of the bibliography's entry `key` |
| `\footnote{text}` | a footnote on what precedes it |

Two backticks together are never a code span: they open a quotation, which the
draft closes with two apostrophes. The LaTeX backend writes both as they are,
and the mpark and org backends write each as `"`. Displayed mathematics is
written `$$...$$` by the mpark backend and `\[...\]` by the org backend. A
backslash that is not a macro's cannot be written. The importer keeps the
draft's forced line break, `\\`, beside the text as it does `\-` and `\brk{}`,
so a docblock does not say it, and drops the spacing macro `\@`.

A footnote's text is prose: it holds what a paragraph holds, code spans and the
macros above included, less `\tref` and another footnote. Its braces balance;
one in a code span, in `$...$` or written `\{` does not count. The mark stands
where the macro does, so write it against the word it annotates:
`fails.\footnote{Or aborts.}`.

An element's macro is its tag only at the start of a docblock line. Anywhere
else on a line, after `\item` or `\cell` too, it is the element's name, which
prints as the element's label and a colon:

```cpp
//! \remarks The order in the \returns element is reversed.
//! \item \mandates The expression is well-formed.
```

A further paragraph that begins with an element's name stands on the line of
its `\par`, `\par \expects ...`, where the name does not start the line.

One of the draft's index macros in running text, `\indextext{block (execution)}`,
`\indexlibraryglobal{x}` and the rest of the `\index...` family, is written as
the draft writes it, at the place its entry belongs, the start of a line
included. It prints nothing: the LaTeX backend writes it back on a line of its
own, ended with `%`, the mpark and org backends leave it out, and the wording
diff does not count it. Entries that head an element's first paragraph are
written after the tag, `\effects \indextext{x}Blocks ...`, and the LaTeX
backend puts them above the element's macro, where the draft has them.

These are the macros `specgen import` reads from the draft's own text (see
[Reading the working draft's LaTeX](#reading-the-working-drafts-latex) for how
each prints), so a sentence typed here and the same sentence inherited from the
draft are the same wording to the wording diff. Any other macro stays text: the LaTeX backend passes it
through, and the mpark and org backends print it as written.

Outside backticks, `&`, `%` and `#` are the characters themselves: the LaTeX
backend writes them `\&`, `\%` and `\#`, and the other two backends as they
are. A docblock may also write them `\&`, `\%` and `\#`, the draft's own
spelling, which is read as the same character, so either spelling is right in
all three backends. The importer reads the draft's `\&`, `\%` and `\#` in
prose the same way.

Write literal C++ characters inside backticks, including `&` and `&&`.
The LaTeX backend escapes text-mode special characters inside `\tcode`;
semantic span macros retain their LaTeX spelling. Org's LaTeX inline snippets
use the same escaping. Code blocks and item declarations keep literal code
and any authored `@...@` escapes.

Labelled elements and leading unlabelled prose may contain authored itemizations:

```cpp
//! \constraints All of the following are true:
//! \item `T` is complete, and
//! \item `T` meets the requirements in \iref{some.requirements}.
```

Each nonblank line that follows an item continues that item. A blank decorated
line closes the item. Another `\item` then continues the list; prose resumes
the current body in the same numbered paragraph. A later `\item` starts a new list.
A further blank within resumed prose starts a new numbered paragraph.

A block whose tag is indented past its `\item` line belongs to that item, and
the list goes on after it: a `\codeblock`, a `\formula`, a `\bnf`, an
`\outputblock`, a `\note` or an
`\example`, a table (`\libtab2`, `\lib2dtab2`, `\table`), or a further paragraph
after `\par`. A code block, for one, as the draft writes an item that ends "equivalent to:":

```cpp
//! \effects
//! \item If `has_value()` is `true`, equivalent to:
//!   \codeblock
//!   val = rhs.val;
//!   \endcodeblock
//! \item Otherwise, no effect.
```

An `\item` may have no text of its own, only a block indented under it.

A further paragraph of an item is a `\par` line indented past the `\item`, and
its text under it. Without the `\par`, a line after an item is more of the
item's own text:

```cpp
//! \effects
//! \item If `empty()`, equivalent to:
//!   \codeblock
//!   reset();
//!   \endcodeblock
//!   \par
//!   and `size()` is then zero.
//!   \note The capacity is kept.
//!   \endnote
//! \item Otherwise, no effect.
```

A note or an example under an item has lists of its own, and may stand under an
item of a list that is itself in a note.

A block that is not indented past the `\item` ends the list and stands
on its own. The indentation a code block's lines share with its `\codeblock`
line is the docblock's layout, and is not part of the code.

An `\item` indented past the `\item` before it opens a list inside that item,
the way the draft nests one, and an `\item` indented as the outer items are
goes back to their list. A block goes to the deepest item it is indented
past:

```cpp
//! \effects Blocks until one of:
//! \item a value is ready, and then either
//!   \item it is returned, or
//!   \item it is discarded, equivalent to:
//!     \codeblock
//!     discard();
//!     \endcodeblock
//! \item the timeout expires.
```

To start a new numbered paragraph directly after a list, write two consecutive
blank decorated lines. This works in leading prose and within an element:

```cpp
//! The first paragraph ends with a list:
//! \item the first entry.
//!
//!
//! The second paragraph has its own list:
//! \item the second entry.
```

An element may also contain two-column tables:

```cpp
//! \effects See the following table.
//! \lib2dtab2[optional.assign.copy]{Assignment effects}
//! \column source has a value
//! \column source has no value
//! \row destination has a value
//! \cell assigns the contained value.
//! \cell destroys the contained value.
//! \endlib2dtab2
```

The table requires exactly two `\column` entries, one or more `\row` entries,
and exactly two `\cell` entries per row. Lines without a tag continue the
active caption, column heading, row heading, or cell. `\endlib2dtab2` is
required. Prose after it resumes the element in the same numbered paragraph.
One blank decorated line after the terminator preserves that continuation;
two consecutive blank decorated lines start a new numbered paragraph.
Blank lines within a table do not separate paragraphs.

`\libtab2` produces a flat two-column table, such as an enumeration's meanings.
Here the text on `\row` is the first column, and each row has one `\cell` for
the second:

```cpp
//! \remarks The constants have the meanings shown in the following table.
//! \libtab2[example.errc]{Meaning of `errc` constants}
//! \column constant
//! \column meaning
//! \row `ok`
//! \cell No error occurred.
//! \row `invalid`
//! \cell The input was invalid.
//! \endlibtab2
```

`\lib2dtab2` is a cross-product table: each `\row` is a row heading followed by
two data cells. `\libtab2` is the ordinary two-column form: each `\row` is its
first data cell, followed by one `\cell`. Both require two column headings and
at least one row. Both preserve their position among the element's prose and lists.

`\table` is any other table of the draft: one of the table environments its
`tables.tex` defines, with any number of columns. The line opens as the draft's
`\begin` does, `\table{environment}{caption}{label}`, and `\endtable` closes it:

```cpp
//! \remarks The expressions have the semantics shown in \tref{example.req}.
//! \table{libreqtab4b}[floattable]{Requirements of `It`}{example.req}
//! \column Expression
//! \column Return type
//! \column Operational semantics
//! \column Assertion
//! \row
//! \cell `*r`
//! \cell unspecified
//! \cell
//! \cell `r` is dereferenceable, which a cell
//!   may take several lines to say.
//! \rowsep
//! \row
//! \cell `++r`
//! \cell `X&`
//! \cell
//! \cell
//! \endtable
```

- The environment's other arguments are where the draft writes them: an
  argument in brackets, which `libreqtab4b` and `libsumtab` take, before the
  caption, and the column layout, which `floattable`, `concepttable` and
  `libtab2` require, after the label, as in
  `\table{floattable}{Caption}{example.t}{lx{0.35\hsize}x{0.35\hsize}}`.
- `\row` stands alone on its line, and each of its cells, the first too, is a
  `\cell`. A row has as many as the environment or the layout has columns; a
  `\cell` with no text is an empty one.
- Each `\column` is a heading. More of them than there are columns make a
  second row of headings. `libsumtab` and the `libefftab` family have headings of
  their own and take no `\column`; a `floattable` may go without.
- `\rowsep`, `\capsep` and `\hline`, each on a line of its own after a row's
  cells, are the rule the draft draws after that row. The rules nearly every
  table has are not written: `\topline` over the headings and `\capsep` under
  them. Another rule in either place is, before the first `\column` or after the
  last. Where the environment breaks across pages, one more after the headings'
  own is the rule over the headings the next page repeats, a `\topline` unless
  another is written.

A block whose tag is indented past its `\cell` line belongs to that cell, by the
rule that puts one under an `\item`: a `\codeblock`, a list of `\item`s, a
`\note` or an `\example`, a `\formula`, a `\bnf`, an `\outputblock`, or a
further paragraph after `\par`. The lines under it that are indented as far are
the cell's too. A `\column` takes no blocks.

```cpp
//! \row
//! \cell `a`
//! \cell If `precision` is specified, equivalent to
//!   \codeblock
//!   to_chars(first, last, value, chars_format::hex, precision)
//!   \endcodeblock
//!   \par otherwise.
```

The draft ends a cell or a list item with `tailnote` or `tailexample`, which a
docblock writes `\tailnote` / `\endtailnote` and `\tailexample` /
`\endtailexample`; see below.

The LaTeX backend writes the environment with its arguments, headings and
rules. Mpark writes a pipe table and org an org table of as many columns, under
the table's headings or the environment's; headings in several rows become one,
read down each column, and rules between rows are not shown. Neither of those
tables holds a block, so a table with one in a cell is written another way:
mpark writes pandoc's grid table, and org a list with an item for each row, the
cells under their headings, after a `Table:` line with the caption.

### Notes, examples, and authored code

Use `\note` / `\endnote` and `\example` / `\endexample` inside a
leading description or a labelled element. Their bodies accept ordinary
paragraphs, backticks, `\iref`, lists, tables, and code blocks. Notes and
examples cannot nest, except under an item of a list in one. Their paragraphs do not advance the surrounding wording's
paragraph counter. Prose after a closed block continues the enclosing paragraph;
a subsequent blank decorated line starts a new paragraph.

`\tailnote` / `\endtailnote` and `\tailexample` / `\endtailexample` are the
draft's forms with no paragraph break after them, used at the end of a list
item or a table cell. They are read as a note and an example are; the LaTeX
backend writes the form that was written, and mpark and org write them as a
note and an example.

```cpp
//! \item Otherwise, no effect.
//!   \tailnote The capacity is kept.
//!   \endtailnote
```

A note or an example is part of the paragraph before it, as the draft's
`\begin{note}` is when no `\pnum` precedes it. Two consecutive blank decorated
lines before it make it a numbered paragraph of its own, the rule that already
starts a new paragraph after a list or a table:

```cpp
//! \returns A reference to the element.
//!
//!
//! \note For the overload marked #1, ...
//! \endnote
```

is the draft's `\pnum` `\returns` paragraph followed by a second `\pnum` and the
note. The same two lines before a code block, a list, or a table do the same
for it. A single blank line before a note keeps it in the paragraph before, so
existing docblocks keep their meaning. The first block of a description or an
element opens its paragraph anyway, and nothing inside a note or an example is
numbered.

`\codeblock` / `\endcodeblock` preserves the decorated payload lines,
including indentation and blank lines. Tags inside the payload are literal;
only a line containing `\endcodeblock` closes it. Authored code has no
attached C++ AST and is not introduced as “Equivalent to”. An escape the draft's
own listings use is read as what it stands for, as `specgen import` reads the
draft's: `@\exposid{val}@` is the exposition-only name, which every backend
writes in its own form (`$val$` under mpark), and likewise `@\placeholder{x}@`,
`@\seebelow@` and the draft's other code macros. Any other escape is kept as
authored.

`\formula{label}` / `\endformula` is a displayed formula, the draft's
`formula` environment: the lines between are its mathematics, kept as written,
and the label is what `\eqref{label}` in prose refers to.

```cpp
//! \effects Computes the sum
//! \formula{rand.gencanonical}
//! S = \sum_{i=0}^{k-1} (g_i - \tcode{g.min()}) \cdot R^i
//! \endformula
//! as \eqref{rand.gencanonical} gives it.
```

Like a code block it belongs to the paragraph before it unless two blank
lines precede it, and indented past an `\item` it is that item's. The LaTeX
backend writes the environment and `\eqref`; mpark writes pandoc's display
mathematics (`$$...$$`) and org MathJax's (`\[...\]`) beside the environment
for its LaTeX export, with the draft's own macros rewritten as they are in
`$...$`. Both number the formulas of the rendered document in order, 1, 2,
and so on, with `\tag{n}` at the end of the mathematics, which sets `(n)` to
the formula's right, and each links `\eqref{label}` to its formula, printing
that number in parentheses, under the id `eq:label`: mpark writes an empty span
`[]{#eq:label}` before the mathematics and `[(1)](#eq:label)`; org writes an
HTML anchor in the formula's HTML block, and for the reference the draft's
`\eqref{label}` for LaTeX beside an HTML link. The numbers are the document's
own, so they differ from the Standard's wherever the document is part of a
clause: each `--split` fragment, and each document of a paper written whole,
starts at 1. A reference to a formula the rendered document does not hold, as
one in another fragment, is written as a reference to a subclause is, with the
label. A formula with no label is numbered too, as the draft's environment
numbers it. Pandoc shows the number with `--mathjax`, `--katex` and in LaTeX;
its HTML output with no mathematics option drops it.

`\bnf{ncbnf}` / `\endbnf` is a grammar, the draft's environment of the name in
braces (`ncbnf`, `ncrebnf`, `ncsimplebnf` or `bnf`), and `\outputblock` /
`\endoutputblock` is a program's output, the draft's `outputblock`. The lines
between are kept as written, less the indentation of the opening tag.

```cpp
//! \remarks The format is
//! \bnf{ncbnf}
//! \fmtnontermdef{thread-id-format-spec}\br
//!     \opt{fill-and-align} \opt{width}
//! \endbnf
//! and the program prints
//! \outputblock
//! Hello, World!
//! \endoutputblock
```

They are placed as a code block is. A block holding a line that reads as its own
end tag cannot be written in a docblock, and `specgen header expand` leaves it
out and says so; a formula is the same. The LaTeX backend writes the
environment.

Mpark typesets a grammar as a pandoc line block: a line naming what is defined,
`*x*:` (`*x*::` in a regular-expression grammar), and each alternative on a line
of its own under it, indented further for each `\bnfindent`. A nonterminal is
italic, a terminal is in the code font, `\textnormal{x}` is ordinary text, and
a Unicode character's name is
in small capitals, and `\opt{x}` is followed by a subscript "opt". `\br` or a blank line ends a line;
any other line break is a space, as in LaTeX. A grammar holding a macro that is
not read this way, or mathematics or a bare group, is written as the whole block
preformatted: a `text` code fence with the grammar macros rewritten to what they
print (`x:`, `x_opt`), and a macro with no rewriting as written. Output is
always a `text` code fence, as it is.

Org writes a grammar or output twice, as it does a formula. The LaTeX export
gets the draft's environment with the lines as written. The HTML export gets
HTML: a grammar typeset the same way (`<i>` for a nonterminal, `<code>` for a
terminal, `<sub><i>opt</i></sub>`, `<br>` between lines), and output, or a
grammar that is not read, as a `<pre class="example">`. Other org exports print
neither.

The LaTeX backend writes the draft's note, example, and codeblock environments.
Mpark uses note/example divs and fenced C++ blocks. Org uses `note`, `wgexample`,
and `codeblock` special blocks; `wgexample` requires the corresponding wg21org
exporter support. Informative text still undergoes span and leakage validation,
but it does not satisfy a normative drift obligation or assert a Throws guarantee.

## Extraction markers

- `\effects-equiv` extracts a function body as an *Effects: Equivalent to:*
  block. It removes consumed leading `static_assert`s, inactive conditional
  branches, preprocessing directive lines, specgen comments, and Doxygen
  comments. Draft-form comments within the body remain; extraction begins at
  the first statement, so a comment before it is not included.
- `\returns-expr` renders *Returns*: `E` from a function body that is exactly one
  `return E;`, after any consumed leading `static_assert`s, with `E` rewritten
  like extracted code. A *Returns* names a value and no effects, so any other
  body is an error: use `\effects-equiv` when the body does more than return one
  expression. The marker's old name, `\returns-equiv`, is an error that names
  `\returns-expr`.
- `\constraints-in-decl` retains the requires-clause in the item declaration
  instead of deriving a separate *Constraints:* element. The synopsis keeps the
  clause for that member too.

`\effects-equiv` and an authored `\effects` are mutually exclusive, as are
`\returns-expr` and an authored `\returns`.

By default, associated constraints are removed from the item declaration and
rendered as derived *Constraints*. The synopsis drops the clause for the same
member, in a class body and in a gathered header synopsis, so the two always
agree: a clause is stated once, as *Constraints*, or shown in both under
`\constraints-in-decl`. A member with no item of its own, such as a
`= default` member that is not described, keeps its clause in the synopsis,
since nothing else would state it. A leading run of body-local type aliases
followed by `static_assert`s produces derived *Mandates*. The aliases the
assertions name, directly or through another alias, are introduced ahead of
them by one derived paragraph, in source order and in the draft's sentence:
"Let `U` be `X`.", "Let `U` be `X` and `V` be `Y`.", or "Let `U` be `X`, `V`
be `Y`, and `W` be `Z`.". It comes before any leading prose the author wrote,
so that prose may use the names. Those aliases leave an extracted
equivalent-to body, as the consumed assertions do. An alias only the body uses
stays in the body. An authored leading paragraph that opens "Let `U`"
introduces `U` itself, and no paragraph is derived for it; the alias then
leaves the body only when that paragraph is exactly the draft's sentence with
the alias's own type. Otherwise it stays, and `--validate` reports the binding
stated twice as drift. An
authored `\constraints` or `\mandates` replaces the corresponding derived
wording, and the derivation is retained as evidence for the drift checks. An
empty one, the marker with nothing after it, removes the derived element and
writes nothing in its place; each derived conjunct is then a note unless other
wording in the item reads as it.

The draft often states a condition outside *Constraints*: a copy constructor's
*Remarks* says "This constructor is defined as deleted unless
`is_copy_constructible_v<T>` is `true`", and the item has no *Constraints*.
`\covers constraints P` (or `\covers mandates P`) says that the item's other
wording states the derived conjunct `P`, so it leaves the derived element:

```cpp
//! \covers constraints is_copy_constructible_v<T>
//! \covers constraints !(is_trivially_copy_constructible_v<T>)
//! \effects Initializes `val` with `rhs.val`.
//! \remarks This constructor is defined as deleted unless
//! `is_copy_constructible_v<T>` is `true`. ...
```

Once every conjunct is claimed the derived element is gone; a conjunct no claim
names is still rendered under *Constraints*. A claimed conjunct gives no note.
The claims are checked as `\covers` always is (see [Explicit constraint
coverage](#explicit-constraint-coverage)), and one naming an element the item
does not derive is an Error.

## Inheriting a description

`\asdraft` says a declaration's description is the baseline's. It is for a paper
whose change to a member leaves its wording alone, such as adding `constexpr`:
the wording comes from the working draft rather than being retyped, and cannot
drift from it.

```cpp
//! \asdraft
template <class T>
constexpr optional<T>& optional<T>::operator=(nullopt_t) noexcept { /* ... */ }
```

The item takes its description from the baseline item of the same section that
declares the same names and whose signature reads most like its own, each
baseline item once; the diff's own measure, so adding `constexpr` does not break
the pairing. Name a baseline with `--baseline-draft`, or any of the other
baselines; with none the run is an error, since there is nothing to inherit
from. An item with no pair is an error naming its signature and the section. An
`\asdraft` item cannot be `\omit`, `\merge` or `\elsewhere`.

The draft's index does not name an exposition-only member, so its item there has
no names to pair by. An item that finds no baseline item of its names pairs with
one that has none, if their declarations read alike. That is how an
exposition-only member variable inherits:

```cpp
//! \asdraft
//! \expos
//! \seebelow
template <class VT>
static constexpr bool is_callable_from = /* ... */;
```

An exposition-only concept or variable at namespace scope has no item: its
description is written beside its synopsis. `\asdraft` on one pairs by the
synopsis's declaration instead, with the draft's declaration that reads most
like it, whether the draft writes that as an item or as a declaration in a code
block. It inherits that item's description, or, where the declaration has none
of its own, as [concept.booleantestable] writes *boolean-testable-impl*, the
paragraphs after it up to the next declaration. An exposition-only alias in a
class is a line of the class synopsis, and `\asdraft` on one is an error.

Elements the docblock authors replace the inherited element of the same kind,
which is how a paper changes one paragraph of an item and leaves the rest:

```cpp
//! \asdraft
//! \remarks The expression is potentially-throwing only if `T`'s constructor is.
```

The requires-clause and `static_assert` derivations still run. They do not
replace the draft's *Constraints* or *Mandates*; they are what those are checked
against, as authored wording is (see [Explicit constraint
coverage](#explicit-constraint-coverage)). A predicate the draft states in words
the checker cannot read is acknowledged with `\covers` naming the element:

```cpp
//! \asdraft
//! \covers constraints !detail::is_in_place_type<remove_cvref_t<F>>
```

A derived element the baseline has no counterpart for stays, as new wording.

A paper wants two renderings of the same header: the wording itself, and its
diff against the draft. `--baseline-draft <dir>` gives the diff.
`--inherit-draft <dir>` takes the same directory but only resolves `\asdraft`
from it, and renders the paper's own wording with no marks:

```sh
specgen generate hdr.hpp --inherit-draft draft/source --backend latex -o wording.tex -- -Iinclude
specgen generate hdr.hpp --baseline-draft draft/source --backend latex -o diff.tex -- -Iinclude
```

The two flags together are an error, since the second already inherits. Both
list the draft files they read in a `--depfile`.

### The paper as an edit of the draft's source

A third output is the draft's own source with the paper applied, ready to commit
on a branch of the draft and open as a pull request there:

```sh
specgen generate hdr.hpp --apply-to-draft draft/source -o edited -- -Iinclude
```

`--apply-to-draft <dir>` resolves `\asdraft` against the draft in that
directory, as `--inherit-draft` does. Instead of rendering wording, it pairs the
paper's subclauses with the draft's, as the wording diff does, and makes each
change in the draft's `.tex` file as an edit of only the bytes that change. Each
changed file is written, under its own name, to the directory `-o` names, and
stderr says how many edits each has. Everything else stays as the draft has it,
byte for byte: line breaks, `\indexlibrary*` entries, `%` comments, and the
layout of synopses and items. With several headers, edits to one file are made
together.

A change to the code of a declaration or of a synopsis is placed token by
token: a token added, removed or replaced. Code is compared with its layout
ignored, so a declaration the generator lays out differently from the draft is
not a change, and an added `constexpr` is written into the draft's own line,
with the space the paper has beside it. Tokens the paper writes on lines of
their own, ahead of a line of the draft's, such as an access specifier and the
member under it, are added as those lines, laid out as the paper has them.

A changed description replaces only what changed. The draft's paragraph and
the paper's are each laid out a sentence to a line, as the draft writes them,
and compared line by line: a sentence the paper keeps stays as the draft's
source has it, byte for byte, and a sentence it changes, adds or removes is a
line replaced, added or removed. Where the draft's source does not say what the
generator says, up to its line breaks (a `%` comment inside the paragraph, a
macro spelled another way), the numbered paragraph that changed is replaced
whole; when the paper's description has more or fewer numbered paragraphs than
the draft's, the description is.

A declaration the paper adds to an item, such as an overload joining an `\also`
group, is written as lines of the draft's `itemdecl`, after the declaration it
follows; one the paper removes goes with its lines. An item, a synopsis, a
paragraph or a subclause the paper adds is written after the draft's node the
paper puts before it, separated by a blank line. A subclause takes the `\rSec`
level of the subclauses beside it, or one below the subclause it is in. A node
the paper removes is taken out, together with the blank line after it and any
`%` comment lines directly above it, with no blank line between.

Any other change is an error naming it and is not placed, such as a change
that cuts an exposition-only name. The other edits are still written, and the
run exits 1. A declaration outside every subclause has no place in the draft,
so it is left out with a warning.

The edited draft is the whole output, so the option takes no baseline, no
`--inherit-draft`, and no `--split`, `--validate` or `--paper`.

The same marker works one level up. On a class definition's docblock, `\asdraft`
takes the class's own description (its *Recommended practice*, notes and prose)
from the baseline item of the section that has no declaration; as a detached
block of its own under a `\rSec`, it takes that section's prose:

```cpp
// \rSec4[func.wrap.move.general]{General}

//! \asdraft

// \rSec4[func.wrap.move.class]{Class template \tcode{move_only_function}}

//! \asdraft
//! \asdraft-synopsis
template <class R, class... ArgTypes>
class move_only_function<R(ArgTypes...)> { /* ... */ };
```

A description with no declaration pairs with a baseline description with no
declaration of the same section, in order; the draft's `itemdescr`s with no
`itemdecl` ([above](#a-description-with-no-declaration)) pair with the header's
`\itemdescr` ones, and running prose with running prose. `\asdraft` pairs members and
descriptions only; the synopsis is a separate request, below.
`--emit-ir` with no baseline keeps the marker in the IR (`as_draft`, and
`covers` for the claims), and `render --from-ir` with `--baseline-ir` resolves
it.

### An inherited synopsis, and a synopsis that agrees with the code

`\asdraft-synopsis` on a class takes the baseline synopsis of the same class,
which cannot be extracted when the draft's class has placeholders (`\cv{}`,
`noexcept(\placeholder{noex})`). The class's own declarations still generate a
synopsis; it is kept beside the inherited one (`declared` in the IR), and the
declarations it holds are paired with the inherited synopsis's by name and then
by how alike they read. For each pair, the specifiers `constexpr`, `explicit` and
`noexcept` are written as the declarations have them, so the draft's layout,
placeholders and comments stay and only what the paper changed is different. A
`noexcept` whose operand is a placeholder agrees with either. `static`,
`friend`, `= default` and `= delete` cannot be written, and are warnings naming
the declaration, as is a class member the synopsis leaves out.

A declaration the synopsis has and the class does not make may be one the class
has from a base class. The check reads the member functions of the class's
bases, as Clang has them, and compares the synopsis line with the base's
declaration of the same name. A base that depends on the class's template
parameters, such as `detail::call_base<move_only_function<Sig>, Sig>`, may be
any specialization of its template, so each defined one is a candidate (the
primary template, each partial specialization, each explicit specialization),
and the line has to agree with every one that declares the name. A disagreement
is a warning naming the base class's declaration. Constructors, destructors,
`operator=` and private members are not inherited and are not read. A line that
neither the class nor any base declares is a note.

Such a member has no declaration in the class to take specifiers from, and it
may have an item of its own, typed as a detached `\verbatim-itemdecl`:

```cpp
//! \asdraft
//! \asdraft-synopsis
template <class Sig>
class move_only_function<Sig> : public detail::call_base<move_only_function<Sig>, Sig> { /* ... */ };

// \rSec4[func.wrap.move.inv]{Invocation}

//! \asdraft
//! \verbatim-itemdecl
//! constexpr R operator()(ArgTypes... args) @\cv{}@ @\placeholder{ref}@ noexcept(@\placeholder{noex}@);
```

The synopsis line for `operator()` then takes `constexpr`, `explicit` and
`noexcept` from that item, so the two declarations of the member agree. The item
is looked for by name among the items of the section the synopsis is in, then of
each enclosing section in turn, as far as the top-level one; a synopsis outside
every section looks through the whole document. The nearest section with an item
of that name decides, and overloads pair by how alike they read. A declaration
the class makes is never taken from an item.

Any synopsis that is text rather than extraction is checked the same way, under
`--validate`: a `\verbatim-synopsis` is compared with the declarations of its
class, and each disagreement on those specifiers is a warning, and a declaration
only one side has is a warning or, for the synopsis's own, a note. A declaration
the synopsis has and the class does not is also compared with the item that
declares it, found as above, and a disagreement on `constexpr`, `explicit` or
`noexcept` is a warning: a typed synopsis is not patched, so this is what says
its line and the item differ. `\asdraft-synopsis` and `\verbatim-synopsis` are
exclusive, and `\asdraft-synopsis` applies only to a class definition.

## Placement and grouping markers

- `\omit` excludes a declaration entirely. On a deduction guide written right
  after its class template, which the class's synopsis otherwise ends with as
  the draft has it, `\omit` leaves the guide out of that synopsis.
- `\omit noexcept` and `\omit default` leave a part of a function's
  declaration out of the wording and keep the declaration: what an
  implementation declares beyond the standard. `\omit noexcept` drops a
  strengthened exception specification, which [res.on.exception.handling]
  allows, so `constexpr expected() noexcept(is_nothrow_default_constructible_v<T>)`
  reads the draft's `constexpr expected();`. `\omit default` drops `= default`
  from a special member the standard declares and does not define. Either
  applies to the synopsis, class or header, and to the item declaration alike,
  and is written where `\seebelow` would be: on the definition's docblock, or
  on the declaration's in the class.
- `\elsewhere` excludes a declaration from generated wording and records that
  the paper declares the name by hand elsewhere. When several headers are
  rendered together, the name is visible to validation in the sibling
  documents. Use it instead of `\omit` when generated wording legitimately
  names such a hand-authored declaration. It is mutually exclusive with
  `\omit`, `\merge`, and `\expos`.
- `\merge` suppresses a declaration that another specification entity
  represents. It removes the marked declaration from the synopsis and the
  wording; on a namespace-scope record definition, it suppresses the record's
  entire contribution. The usual case is a conditionally trivial special
  member: a defaulted twin marked `\merge`, constrained to the cases in which
  `T`'s member is trivial, and a user-provided survivor that carries the
  wording. The conjunct of the survivor's `requires`-clause that serves only to
  distinguish it from the twin (its `!X` against the twin's `X`) is dropped from
  the synopsis, the item declaration, and the derived *Constraints*, since the
  pair is one entity: `requires copy_constructible<T> &&
  (!is_trivially_copy_constructible_v<T>)` renders as `requires
  copy_constructible<T>`. This applies to a trailing clause written as a flat
  `&&` chain; any other shape is left whole.
- `\describe` forces an item declaration for a documented `= default` or
  `= delete` entity.
- A deleted function reads `= delete;` in a synopsis and in an item
  declaration however the header spells the tail. A C++26 message
  (`= delete("reason")`) is dropped, and so is a macro standing for the
  keyword, so a header that writes `= MY_DELETE("reason")` to compile before
  C++26 generates the same wording as one that writes `= delete`.
- A specifier spelled through a macro reads as what the macro expands to in
  this translation unit, in a synopsis and in an item declaration:
  `inline DEMO_CONSTEXPR int f();` with `#define DEMO_CONSTEXPR constexpr` reads
  `inline constexpr int f();`, and a macro that expands to nothing is dropped
  with the space beside it. A long declaration is wrapped where the expansion
  puts it, not where the macro's name would. This covers an object-like macro whose expansion is
  keywords alone, or nothing, or another such macro. A function-like macro, or
  one whose expansion holds a number, a name that is not such a macro, or an
  attribute, is left as written. The expansion is the one in effect where the
  macro is used, so a header that `#undef`s its macro at the end, so as not to
  leak it, reads the same; a macro whose uses expanded different definitions is
  left as written. Whether the expansion is the one the wording wants is
  settled with a `-D` after the `--`. A declaration or a definition whose first token comes
  from a macro is where it is written, so its docblock attaches to it and its
  item is placed with its class's other members. A declaration that a
  function-like macro stamps out, its name and all, is the macro's, and
  produces no wording.
- A bare `\also`, or an empty docblock, joins an overload's signature to the
  preceding described item in the same section.
- `\group id` names a group primary. `\also id` joins that earlier primary in
  the same section when the declarations are not adjacent. Targets are resolved
  from left to right, so forward and cross-section targets are invalid.
- `\at stable.name` routes an in-class documented member, a folded-in namespace
  entity, or a class's own wording to the named section, overriding the
  inferred placement. On a class, it carries both the class-scope mandates
  paragraph and the class description.

An `\also` block should contain no description elements. `\group` and `\also`
are mutually exclusive in the same docblock.

## Synopsis and spelling markers

specgen normalizes the spellings about which the draft is strict, so a header
may follow its own house style. `T const&` and `const T&` both render as
`const T&`, and `T *p` renders as `T* p`; whichever the library writes, the
wording follows [structure.specifications].

- `\expos` marks an entity as exposition-only. The default spelling removes trailing
  underscores and changes the remaining underscores to hyphens; `\expos(name)`
  supplies the exact exposition name. Namespace-scope concepts, variable
  templates, variables, enumerations, aliases, alias templates, classes, and
  class templates may be marked, as may class members. The uses of an exposition-only
  enumeration, both its type and a qualified enumerator, also render under the
  exposition name. A **nested class** may be marked as well; with a bare
  `\seebelow` it renders as a declaration, `class $iterator$; // exposition
  only`, which is how the draft writes a view's iterator. Its own members are
  exposition-only with it, so an extracted body that names one uses the
  exposition name. An exposition-only class's constructors and destructor are
  named the way the class is, `$iterator$(int handle);` and `~$iterator$();`,
  as the draft writes them.

  In a description, a backticked span names an exposition-only member of the
  class by either spelling, anywhere in the span: `` `value_ == 0` `` and
  `` `value == 0` `` both render `\tcode{\exposid{value} == 0}`, as an
  extracted body would. Wording can therefore be written in the paper's
  vocabulary or the header's. The exposition name is matched as text, so a
  name the wording already uses for something else is not read as one: a
  parameter called `value`, or a member function `value()`, stays what it is,
  and only `value_` then names the exposition-only member. A nested class's
  wording can use its enclosing class's names the same way, so `end()` in an
  iterator's description is the view's `end()`, not the iterator's `end_`. A
  name reached through a scope, as in `ns::value`, belongs to that scope, and
  an exposition name followed directly by `<`, as in `value<int>`, is a
  template's. A span already written in mpark's spelling, `` `$value$` ``, is
  the exposition name and is not wrapped again. The contents of a
  string literal and of a `\codeblock` are left as written; a code block names an
  exposition-only member with the draft's escape, `@\exposid{value}@`.

  A partial or explicit specialization follows its primary and needs no marker
  of its own: it is the same entity and renders under the same exposition name.
  The marked declaration may reside in an included implementation header
  outside the document's extent; uses in the specified document still render as
  `\exposid`, so moving machinery into a `detail/` header does not force it back
  into the public header. The marker does not bring that declaration into the
  document; only the uses that the document reaches are rewritten. On a
  namespace-scope `using` declaration, `\expos` marks the introduced name and
  its target without emitting the `using` line itself; uses through the
  declaration render under the exposition name, whatever kind of entity the
  target is, and an enumerator of an exposition-only enumeration reached that
  way is not reported as foreign.

  A forward declaration of a marked class or class template is reproduced as
  an exposition-only declaration, `struct $token$; // exposition only`, ahead
  of the definition. Such a declaration is usually there because the synopsis
  needs it to compile, which is what marking the class suggests. A public component header
  included inside a gathered `.syn` region differs: it is part of the
  document's extent, so its declarations contribute to that synopsis.
- A bare `\seebelow` masks a function's return type: a leading return type
  entirely, and an explicit trailing return type as `auto f(...) -> see below;`,
  preserving the trailing form. `\seebelow noexcept` and `\seebelow explicit`
  mask only the condition inside that specifier. On a documented in-class type
  alias, or a documented namespace-scope alias, a bare `\seebelow` masks the
  complete right-hand side.

  On a documented namespace-scope variable or variable template, a bare
  `\seebelow` renders the declared type as *unspecified* and drops the
  initializer, which is the customization-point-object form,
  `inline constexpr unspecified name;`. On a documented static data member, a
  bare `\seebelow` drops only the initializer, and only from the item
  declaration, as the draft writes `static constexpr bool is_specialized;` for
  a member whose synopsis declares it `= false`. Combined with `\expos`, a
  namespace variable's two masks compose:
  `inline constexpr unspecified $name$; // exposition only`. The targeted forms
  do not apply to a variable or a static data member, and using one is an
  error. On a documented
  namespace-scope concept, a bare `\seebelow` masks the constraint-expression,
  as it masks an alias's right-hand side. Both compose with `\expos`: an alias
  renders as `using $name$ = see below; // exposition only`, and a concept as
  `template<class T> concept $name$ = see below; // exposition only`.

  An enumeration accepts no form of `\seebelow`: the draft spells neither an
  enum-base nor an enumerator list as *see below*, and a marker that silently
  had no effect would leave a description that contradicts the synopsis beside
  it.
- `\impdef` masks the right-hand side of a documented type alias, in a class or
  at namespace scope, as *implementation-defined*. It applies only to aliases and is mutually exclusive
  with `\seebelow`.
- `\freestanding` and `\freestanding-deleted` add the corresponding literal
  draft comment to a function declaration in the class synopsis.
- `\specified`, written as the docblock of a `namespace`, makes that namespace
  part of the specified interface: declarations in it render inside a
  `namespace views { … }` block in the header synopsis, a class defined in it
  encloses as `namespace std::views { … }`, and a function's or variable's item
  declaration qualifies its name, `views::adapt`, as the draft writes
  `ranges::copy`. A type's item declaration stays bare, and so does a member
  of a class in such a namespace. Marking any one declaration of the
  namespace, in any header the parse reads, is enough. A namespace rooted in
  `std` needs no marker. A qualifier naming a specified namespace is not a
  leak. The marker is an error anywhere but on a namespace, and a namespace's
  docblock carries nothing else, a namespace having no wording of its own.
- `\verbatim-synopsis` is terminal. All following decorated lines form one
  exact synopsis, free of spans, without C++ parsing or formatting. Written as a
  class definition's own docblock (with no blank line before the class), the
  authored text *replaces* the extracted synopsis, while the class's members,
  roster, and routing are processed as usual, including the
  `namespace std {` enclosure that every synopsis receives. Detached, the block
  stands alone as an anonymous synopsis and is left exactly as written, so it
  must supply its own namespace. That holds in a `.syn` section too, when the
  block is all the section contains; beside gathered declarations it is
  appended to their code, inside the enclosure they share.
- `\verbatim-itemdecl` is terminal. Authored elements before it remain the item
  description; all following decorated lines form one exact item declaration,
  free of spans. Multiple declaration lines are not split, parsed, formatted,
  indexed, or interpreted as draft markup. Written as a declaration's own
  docblock, the authored text *replaces* that declaration's extracted item
  declaration, so the item appears once. A detached block stands alone, and is
  paired with `\omit` or `\merge` on the real declaration when one exists, as
  in the hash-specialization pattern.

`\verbatim-synopsis` written as the docblock of anything other than a class or
class-template definition is an error.

A static member marked `\expos` can carry its own description, including a
static member template. Route it with the class's `\ref` group or `\at`.
Its item declaration uses the exposition name; bare `\seebelow` writes
`= see below` in both the synopsis and item declaration. A marker-only
exposition member stays in the synopsis. Non-static data members are described
by their class.

## Validation and diagnostics

Run `generate --validate` as part of the normal authoring loop. Validation
checks:

- Span and authored table structure.
- Coverage: each declaration in a class body must be described,
  exposition-only, defaulted or deleted, explicitly omitted, or represented by
  a merged declaration, and routed wording must name a section that exists.
  This holds for a class whose synopsis is folded into a gathered header
  synopsis too. A *public data member* requires none of these: its
  declaration is its specification, as in the draft's `from_chars_result`, and
  the class's own description may name it. Namespace-scope declarations are
  outside coverage, including those in a gathered header synopsis. A
  namespace-scope function, variable or alias produces wording only when it is
  documented, and an undocumented one is treated as an implementation helper,
  with no finding.
- Leakage: wording, item declarations, equivalent-to bodies, tables, and
  synopses must not name invisible members, surviving implementation namespace
  qualifiers, or bare names that resolve to declarations outside the document.
  A declaration marked `\expos` may reside in an included implementation
  header; otherwise, restate the contract in documented terms or use authored
  prose. A foreign helper and a declaration in the document may legitimately
  share a spelling, such as an enumerator and a generated lookup table; the
  document's declaration prevails, so that collision alone is not reported as
  leakage. Across the several documents of one paper, the names a sibling
  generates, and those it explicitly promises through `\elsewhere` and
  exposition-only `using` declarations, join the same paper-wide visibility
  set.
- Local references in synopsis code must name generated sections. Prose `\iref`
  references may deliberately name external standard subclauses.
- Authored *Constraints* and *Mandates* are checked against the derived
  conjuncts they suppress. Agreement is quiet; a contradiction warns, and a
  conjunct with no recognized authored counterpart is a note, since whether
  the prose covers it in other words is for a person to read. Separately
  rendered derived/authored duplicates still warn. The validator recognizes
  same-type prose and local normative `Let X be Y.` bindings; notes and
  examples supply no evidence.
- An authored *Throws:* paragraph must not contradict an unconditionally
  `noexcept` signature, and *Throws:* Nothing on such a signature is reported
  as redundant. There is deliberately no check in the reverse direction.
- A synopsis must contain code, and an item must have a declaration or a
  description.
- In a class that already marks members exposition-only, unmarked private data
  is noted as a possibly missing `\expos` marker.
- A hidden helper function used only by an unextracted body is noted, unless a
  rendered fragment already exposes the same name, in which case the leakage
  check reports the error.

Docblock and source-structure diagnostics are printed by `generate` as
`<header>:<line>: <severity>: <message>`. They include element-order notes,
duplicate-element warnings, unknown-tag errors, malformed `\rSec` markers,
unrecognized draft-style headings, gathered `.syn` regions that are not closed
before the next section, and errors for a docblock on an entity kind
that produces no wording (a namespace alias, or a function declaration whose
markup belongs on the definition). These diagnostics describe markup on a header
that parsed successfully, so even an error does not prevent output. It does
fail the run: once the output is written, `generate` says how many findings
fail it and exits with status 1. Under `--warnings-as-errors` a warning here
does the same. Always inspect standard error.

`--validate` prints findings as `specgen: <context>: <severity>: <message>`.
After notes and warnings, rendering continues. If any finding has error
severity, every finding is printed, rendering is skipped, and the command exits
with status 1.

The severity says what kind of finding it is. A warning reports something
specgen verified: authored wording that contradicts or repeats what the code
derives, or a *Throws* paragraph on a `noexcept` function. A note points at
something to check outside the tool: a derived conjunct for which specgen
recognized no authored counterpart, private data left unmarked, a hidden
helper used by a body that is not extracted. A note about a derived conjunct
is answered with `\covers`, and an answered one is quiet.

`--warnings-as-errors`, with `--validate`, makes a warning stop the render
and exit with status 1, as an error does. A note never fails a run, so a
build can require a run with no warnings and still read the notes.

The option covers every warning a run prints, including those from reading
the draft under `--inherit-draft`, `--baseline-draft` or `--apply-to-draft`,
such as a construct the importer keeps as raw LaTeX, and those from resolving
`\asdraft`. A warning from the importer does not stop the render: the
wording is written, `generate` says how many such warnings fail the run, and
it exits with status 1.

## Debugging aids

### The declaration interleave

`dump-decls` prints the sequence of declarations and comments in the main file
from which the front end builds the document. It is the first tool to consult
when a section is unexpectedly empty or a docblock attaches to the wrong
declaration:

```sh
specgen dump-decls header.hpp -- -Iinclude
specgen dump-decls header.hpp --compile-commands build
```

It accepts the same compilation-database options and `--` tail as `generate`.
Because it is a debugging command, it does not reject a header on which Clang
reports a parse error: it warns and prints the possibly incomplete interleave.
It reads exactly one header: naming several is a usage error, and a header
that cannot be read is an error.

### The JSON intermediate representation

Internally, `generate` lowers the parsed header to a JSON intermediate
representation (IR) and renders that. The IR is the boundary between parsing
and presentation, and the test suite relies on it heavily; for authoring a
paper it is seldom needed. It is useful for examining exactly what the front
end extracted, and for rendering on a machine that has no Clang headers to
parse against, since rendering IR invokes no compiler.

`generate --emit-ir` writes the document as IR instead of rendering it, and
`render --from-ir` renders IR:

```sh
specgen generate --emit-ir header.hpp -o wording.json -- -Iinclude
specgen render --from-ir wording.json --validate --backend latex -o wording.tex
```

Standard input connects the two without a temporary file:

```sh
specgen generate --emit-ir header.hpp -- -Iinclude |
  specgen render --from-ir - --validate --backend latex
```

Both routes produce the same wording as the single `generate` command, byte for
byte. The golden suite's `.singlepass` cases verify this with the `latex`
backend for every golden case generated from a corpus header.

`--emit-ir` stops before validation and the backends, so it rejects
`--validate` and every option that steers a backend, including an explicit
`--backend`, rather than ignoring them. It accepts `-o`, `--depfile`,
`--dep-target`, and the compilation-database options. The IR format holds one document per file,
so `--emit-ir` takes exactly one header.

`render` accepts these options:

```text
specgen render --from-ir <file|-> [--from-ir <file>...]
               [--backend latex|mpark|org]
               [--validate]
               [--paper] [--new-root <name>]
               [--base-heading-level <n>] [--base-section-depth <n>]
               [--section-number <name>=<number>]...
               [-o|--output <file>]
               [--split <dir>] [--root <name>...]
               [--depfile <file>] [--dep-target <name>]
```

Each has the meaning it has for `generate`. `--from-ir` may be repeated, once
per document of one paper, which `render` then treats as `generate` treats
several headers: `--validate` runs across the union of the documents'
documented names, and `--root`, when given at all, is repeated and pairs with
each `--from-ir` in order. `render --depfile` names the IR files the render
read as its prerequisites; `--from-ir -` reads standard input, which is not a
file, so it is left out.

### Reading the working draft's LaTeX

`import` is the other way into the IR: it reads subclauses of the C++ working
draft's LaTeX source, so wording a paper does not change can come from the draft
rather than be retyped. It runs no compiler, like `render`.

```sh
specgen import draft/source/utilities.tex --section func.wrap.move -o func.wrap.move.json
specgen render --from-ir func.wrap.move.json --backend mpark
```

`--section <stable-name>` names a subclause; it is imported with its
subsections, and the option may be repeated, giving one top-level section per
use in the order named. A name the file does not contain is an error and the
command exits 1. With no `-o`, the IR goes to standard output. The command reads
one source file; a paper whose subclauses live in several files runs it once per
file.

The importer reads what the LaTeX backend writes, so a subclause the backend
wrote comes back as the same wording: `\rSecN`, `\pnum`, the element tags,
`itemdecl` and `itemdescr` (with one item per `itemdecl`, its declarations split
at the `;`; an `itemdescr` with no `itemdecl` before it is an item with no
declaration, and is written back so), `codeblock`, `itemize`, `note` and `example`, and the inline
macros the IR has a kind for. The exceptions are layout only: line breaks inside
a paragraph, `\vspace` and an empty `\mbox{}`
are dropped, and `\par` is read as the paragraph break it is. The
`\indexlibrary...` entries of an item are written with its `itemdecl`; an
index macro in running text is kept in the text where it stood, and one that
stood alone between two blocks heads the paragraph that follows, or, where a
block follows it or nothing does, ends the paragraph before. How the draft laid
such an entry out is kept too (with or without `%`, in the middle of a line,
above or below an element's macro), so the LaTeX backend writes it as the draft
did; a docblock does not say that, and an item written through one comes back
in the common layout. The
`\end{itemize}` left over where an item was lifted out of a list is dropped;
any other list end with no list open is kept as raw LaTeX.
The draft's line-break hints are kept; see below.
The LaTeX backend writes `\caret` and `\reflexpr{x}` back, around an argument
that holds a placeholder or mathematics too. Markdown and org print `^^` and
the argument, as that code prints anywhere else. A docblock writes the
characters, and they read back as characters.

The draft's own vocabulary is read too, where the IR has a kind for it. In
prose:

| The draft writes | It is read as | mpark | org |
| --- | --- | --- | --- |
| `\iref{x}` | a reference in parentheses | `([x](){.sref})` | a link in parentheses |
| `\ref{x}` | the same reference, bare | `[x](){.sref}` | the link alone |
| `\libconcept{c}` | a library concept | `` `c` `` | `~c~` |
| `\exposconcept{c}` | an exposition-only concept | `` `$c$` `` | italic code |
| `\placeholder{p}`, `\cv{}` | a placeholder | `*p*` | italic |
| `\cvqual{cv2}` | a placeholder for cv-qualifiers | `*cv2*` | italic |
| `\oldconcept{X}` | a C++17 named requirement | `*Cpp17X*` | italic |
| `\keyword{k}` | a keyword, named as one | `` `k` `` | code; `\keyword{k}` in its LaTeX export |
| `\tref{t}` | a reference to a table | a link to its caption | a link |
| `\term{x}`, `\defn{x}` | a term, used or defined | `*x*` | italic |
| `\Fundescx{X}` | an element named in running text | `*X*` | italic |
| `\indextext{x}` and the other index macros | an index entry, kept as written | nothing | nothing |
| `\caret`, `\reflexpr{x}` in code | the characters `^` and `^^x`, with the macro noted | the characters | the characters |
| `\returns` and the other element macros, away from where an element starts | the element's name | `*Returns*:` | italic label and a colon |
| `\impldef{index}` | "implementation-defined", indexed | the words | the words |
| `\ntbs`, `\ntmbs` | "NTBS", "NTMBS" in small capitals | `[ntbs]{.smallcaps}`, `[ntmbs]{.smallcaps}` | a small-capitals span in HTML |
| `\Cpp{}` | "C++" | `C++` | `C++` |
| `\ldots`, `\IsoFloatUndated`, `\textregistered` | an ellipsis, "ISO/IEC 60559", a mark | `...`, the words, `®` | the same |
| `\ucode{4dc0}`, `\uname{x}`, `\unicode{4dc0}{x}` | a code point, a name in small capitals, both | `U+4DC0`, `[x]{.smallcaps}`, `U+4DC0 [x]{.smallcaps}` | the same, the name in a small-capitals span in HTML |
| `\logop{and}` | a logical operator in small capitals | `[and]{.smallcaps}` | a small-capitals span in HTML |
| `\state{e}{i}` | state `i` of engine `e` | `` `e`~_i_~ `` | code and a subscript |
| `\mname{LINE}` | the macro `__LINE__` | `` `__LINE__` `` | code; `\mname` in its LaTeX export |
| `\verb\|x\|` | characters as they are | `` `x` `` | code; `\verb` in its LaTeX export |
| `\textbf{x}`, `\mbox{x}` | bold, or one line | `**x**`, `x` | bold, or plain |
| `\regrammarterm{x}`, `\locgrammarterm{x}` | a nonterminal | `*x*` | italic |
| `\exposconceptx{c}{index}` | an exposition-only concept | `` `$c$` `` | italic code |
| `\defnadjx{adjective}{noun}{index}` | a term defined here | `*adjective noun*` | italic |
| `\defnoldconcept{X}` | a named requirement, defined | `*Cpp17X*` | italic |
| `\oldconceptname{X}` | its bare name | `Cpp17X` | upright |
| `\newoldconcept{X}` | a named requirement after C++17 | `*X*` | italic |
| `\xrefc{7.24.6}` | "See also: ISO C, 7.24.6" | the words | the words |
| `\supercite{key}` | the entry's number, raised | `[key]` | `[key]` |
| `$N \log N$` | mathematics | pandoc mathematics, `$N \log N$` | `\(N \log N\)` for MathJax; as written in its LaTeX export |
| `\bigoh{x}` | the order of `x` | `$\mathcal{O}(x)$` | `\(\mathcal{O}(x)\)`; the macro in its LaTeX export |
| `\libheader{x}` | a library header | `` `<x>` `` | `~<x>~` |
| `\libheaderref{x}` | a header and its synopsis | `` `<x>` `` and the link to [x.syn] | `~<x>~` and the link |
| `\grammarterm{x}`, `\fmtgrammarterm{x}` | a nonterminal | `*x*` | italic |
| `\defnx{words}{index}`, `\defnadj{adjective}{noun}` | a term defined here | `*words*`, `*adjective noun*` | italic |
| `\range{a}{b}` and `\crange`, `\brange`, `\orange` | a range, by its kind | `` `[a, b)` `` | code; the macro in its LaTeX export |
| `\countedrange{p}{n}` | a counted range | `` `p + [0, n)` `` | code; the macro in its LaTeX export |

A term's words may hold code, as `\term{valid value type for \tcode{expected}}`
does; anything else in them keeps the whole term as raw LaTeX. The LaTeX
backend writes `\ntbs` as the draft did, `\ntbs{}` before a space or bare
before punctuation, and `\ntbs{}` for one a docblock wrote. Neither that
choice nor the index text of an `\impldef` is compared by the wording diff.

And in code, which is a `\tcode` in prose or an `@...@` escape in a listing:

| The draft writes | It is read as | mpark | org (HTML) |
| --- | --- | --- | --- |
| `\exposid{x}` | an exposition-only name | `$x$` | `<var>x</var>` |
| `\placeholder{p}`, `\cv{}` | a placeholder | `$p$` | `<var>p</var>` |
| `\cvqual{cv2}` | a placeholder for cv-qualifiers | `$cv2$` | `<var>cv2</var>` |
| `\opt{x}` | code that may be absent | `x@~_opt_~@` | `x<sub><var>opt</var></sub>` |
| `\seebelow`, `\impdef` | the fixed phrases | `$see below$` | `<var>see below</var>` |
| `\ref{x}` in a comment | a reference | `@[x](){.sref}@` | `[x]` |
| `$i$` in a `\tcode` | a variable of the mathematics around the code | `$i$` | `<var>i</var>` |
| `$_i$`, `$_{10}$` in a `\tcode` | a subscript | `@~_i_~@`, `@~10~@` | `<sub><var>i</var></sub>`, `<sub>10</sub>` |
| `$r_K$` in a `\tcode` | a variable and its subscript | `$r$@~_K_~@` | `<var>r</var><sub><var>K</var></sub>` |
| `$\tcode{T}_i$` in a `\tcode` | a subscript on code, as `T$_i$` is | `T@~_i_~@` | `T<sub><var>i</var></sub>` |
| `$\dotsc$` in a `\tcode` | the elements left out of a sequence | `...` | `...` |
| `$i_\tcode{x}$` in a `\tcode` | a variable and code as its subscript | `$i$@~x~@` | `<var>i</var><sub>x</sub>` |
| `$p_{i-1}$` in a `\tcode` | a variable and an expression as its subscript | `$p$@~_i_-1~@` | `<var>p</var><sub><var>i</var>-1</sub>` |
| `$\tcode{Ds}_{\tcode{T}}$` in a `\tcode` | code and code as its subscript | `Ds@~T~@` | `Ds<sub>T</sub>` |
| `$\tcode{\placeholder{it}}_i$` in a `\tcode` | a placeholder and its subscript | `$it$@~_i_~@` | `<var>it</var><sub><var>i</var></sub>` |
| `$\tcode{I}^\text{th}$`, `$i^\text{th}$` | an ordinal suffix | `I@^th^@` | `I<sup>th</sup>` |
| `$\rho$`, `$a + 0$` in a `\tcode` | mathematics with no other kind | `@$\rho$@` | `\(\rho\)` |

The argument of `\opt` has to be code and nothing else: an `\opt` around
another macro, as the format grammar writes, is not read.

Mathematics inside a `\tcode` is read when it is a variable (letters alone), a
subscript (one letter or digit, or a group of them, which may hold `+` and
`-`), a subscript on a variable, on code or on a placeholder, code as the
subscript of a variable or of code, any of those but a lone subscript followed
by an ordinal suffix (`^\text{th}`, `st`, `nd` or `rd`), or `\dotsc`. In a
subscript, letters are italic and digits and operators upright, as mathematics
sets them. The code's text has the variable as its name, the
subscript after an underscore and the ellipsis as three dots, so
`\tcode{std::forward<T$_i$>(get<$i$>(u))}` reads `std::forward<T_i>(get<i>(u))`
and `\tcode{T$_0$, $\dotsc$, T$_n$}` reads `T_0, ..., T_n`.

The draft writes a subscript on code two ways, `T$_i$` and `$\tcode{T}_i$`,
which print alike. Both are read as the same code, so the wording diff does not
tell them apart, and the LaTeX backend writes each back as it was: where the
mathematics opens is kept beside the code, as the line-break hints are, and so
is the group the draft sometimes puts around a subscript of one character there
(`$\tcode{B}_{1}$`). A subscript with no code before it in the mathematics comes
back without such a group (`$_{N}$` as `$_N$`), which the draft does not write.

Any other mathematics there, such as an expression (`$i - 1$`) or a Greek
letter (`$\rho$`), is kept as the draft's own LaTeX in a span of its own, and
the code around it is still read as code. The LaTeX backend writes it back as
it was, mpark writes it as TeX mathematics (`@$\rho$@`), and org's HTML as
`\(\rho\)` for MathJax.

In running text, mathematics that reads as one of the shapes above is read the
same way, as a code inline marked as mathematics (`"math": true` in the IR):
`$i$`, `$\tcode{T}_i$`, `$r_K$` and `$i^\text{th}$`. The LaTeX backend writes
it back without a `\tcode` around it, and mpark and org set the code in it in
the code font and the rest as mathematics (`` `T`~_i_~ `` in mpark). Any other
mathematics in running text, such as `$[0, N)$` or `$N \log N$`, is kept as raw
LaTeX, and the command warns.

The LaTeX backend writes each back as the macro it was read from. That
includes the choice between a macro and its no-italic-correction twin
(`\exposidnc`, `\placeholdernc`, `\seebelownc`, `\impdefnc`,
`\exposconceptnc`), which the draft makes by hand: the import records which
one was written, so wording inherited with `\asdraft` prints as the draft
spells it. The choice is typesetting, so the wording diff does not report it,
and the mpark and org backends ignore it.

A declaration extracted from the code has no such choice recorded, and takes
the plain macro, `\exposid`, in a listing as in prose: the form the draft's
source writes in a listing thirteen times in fourteen. When a baseline is
named and the item pairs with a baseline item, whether or not it is
`\asdraft`, the declaration takes the baseline's choice for each name the two
share, so an unchanged declaration prints as the draft has it. An extracted
synopsis does the same with the baseline's synopsis of its class: the first
span naming a member takes the form of the first span in the baseline's
synopsis naming it, and so on. With no baseline, or a baseline that was
generated, nothing changes.

The same holds for the draft's line-break hints: `\brk`, `\-`, `\linebreak`
and `\newline`, in a `\tcode`, in running text, or inside a name
(`\exposid{bound-en\-tity}`, `\oldconcept{Unary\-Type\-Trait}`). The code, the
text and the name are read without them, so `std::for\-ward<Args>` is
`std::forward<Args>` to the wording diff and to the mpark and org backends, and
the LaTeX backend writes each hint back where it was. A `\linebreak[2]` or
`\nolinebreak[3]`, which says how much a break is wanted, is dropped.

The draft's tie, `~`, is a space the line may not break at
(`subclause~\ref{x}`). It is read as a space with a hint on it, so the words
on either side are two words to the wording diff. The LaTeX backend writes `~`
back, in running text and in a `\tcode`. It is the one hint the other backends
write too, in running text: `&nbsp;` in mpark and `\nbsp{}` in org. Inside
code they write the space. A tilde in a `\tcode` is the draft's `\~`, and in a
listing the character is the code's own.

A `\pnum` directly before a note, an example, a code block, a list or a table
is that block's own number. The draft writes a note that way when it stands
apart from the prose before it:

```latex
\pnum
\returns
A reference to the element.

\pnum
\begin{note}
For the overload marked \#1, ...
\end{note}
```

The block is read as opening a numbered paragraph (`"opens_paragraph": true` in
the IR), and every backend numbers it: `\pnum` in LaTeX, a `pnum` block around
it in org, and in mpark `[#]{.pnum}` on a line of its own, since a fenced div or
a code fence cannot share a line with the number. Prose after the block is the
rest of that paragraph. A block that is the first thing after an element's tag
opens the element's paragraph and says nothing, as generated wording has it. A
docblock writes this with two blank decorated lines before the block (see
[Notes, examples, and authored code](#notes-examples-and-authored-code)).

A list item can hold a code block, a formula, a grammar, an output block, a
nested list, a note, an example, a table, and prose after any of them, inside the item; mpark and org indent them under the item.
A `tailnote` (the draft's note at the end of an item or a table cell) is a
note, which the LaTeX backend writes back as a `tailnote`. A footnote is part
of the running text it interrupts, in a paragraph or an item, and each backend
writes it in its own form: the draft's `footnote` environment, pandoc's
`^[...]`, org's `[fn::...]`. The draft's `\footnote{...}` is read as the same. A
footnote holding what one cannot, a list or a macro the IR has no kind for
(`\IsoC`, say), is kept whole as raw LaTeX. A list item holding a
numbered (`enumerate`) list is still kept as raw LaTeX. A `floattable` in the shape of a `lib2dtab2` (a row-heading column
and two data columns, `\chdr` and `\rhdr` over them and `\lhdr` on each row,
as [expected.object.swap] has) is read as the same two-dimensional table, and
the LaTeX backend writes it back as the `floattable` it was, with its column
specification; mpark and org write it as any such table.

Any other table of the draft, a `floattable`, a `libsumtab`, one of the
`libreqtab` or `libefftab` families, is the `\table` of [the docblock
grammar](#notes-examples-and-authored-code), with its environment, arguments and
rules kept, and the LaTeX backend writes it back. Index entries on lines of
their own among its rows are dropped, and `\br`, which breaks a line in a cell, is a line-break hint. A
table is read whole or kept whole as raw LaTeX: one with a cell across several
columns (`\multicolumn`), a code block or a list in a cell, or headings a
later page does not repeat is kept. A
`tailnote` in a cell is kept as raw LaTeX about its words.

The wording diff compares this too. A block that opens a numbered paragraph in
one revision and belongs to the paragraph before it in the other is marked
removed where the baseline had it and added where the current revision has it,
so a paper whose paragraph numbers diverge from the draft's shows where.

A macro or environment the IR has no kind for is kept as raw LaTeX, which the
mpark and org backends write as a raw inline, and the command warns, naming the
macro and the subclause. In Markdown, raw LaTeX of several lines is instead a
fenced `latex` code block, so that HTML and LaTeX output both show its source:

```text
specgen: warning: optional.ctor: \keyword has no IR kind and is kept as raw LaTeX
```

The warnings say which kind to add next. Nothing is dropped silently.

`generate --baseline-draft <dir>` runs the same import over the sections a
header generates, as the baseline of the wording diff:

```sh
specgen generate include/beman/example/example.hpp \
  --baseline-draft draft/source --backend mpark -- -Iinclude
```

## Exit behavior

- Successful `generate`, `render`, and `dump-decls` invocations exit with
  status 0.
- Command-line usage errors exit with status 2, as do an unknown command and a
  missing one; both print the usage summary on standard error. `--help` prints
  it on standard output and exits with status 0.
- `generate` exits with status 1 when a header cannot be read, Clang cannot
  build an AST, Clang reports a parse error, or the output cannot be written.
  It never emits plausible partial wording after a C++ parse failure. When it
  renders, it also exits with status 1 on a fragment error or, under
  `--validate`, on an error-severity finding. An error-severity docblock
  finding exits with status 1 too, after the output is written. With several headers, it parses
  all of them before writing anything and stops at the first that fails.
- `render` exits with status 1 on unreadable or invalid JSON, an output
  failure, a fragment error, or an error-severity validation finding.
- Under `--warnings-as-errors`, a warning-severity validation finding exits
  with status 1 from either command, and so does a warning-severity docblock
  finding from `generate`, a warning from reading the draft, or one from
  resolving `\asdraft`. Without `--validate` the option is a
  usage error and exits with status 2.
- A `--depfile` that cannot be written causes exit status 1. It is written
  after every output it names, so a run that reaches that point has already
  produced the wording. `--depfile` with nothing to name as a target, and
  `--dep-target` without `--depfile`, are usage errors and exit with status 2.
- `dump-decls` is diagnostic by design: after a recoverable Clang parse error
  it warns, prints the partial interleave, and exits with status 0. It exits
  with status 1 when the header cannot be read or Clang cannot build an AST,
  and with status 2 when more than one header is named.

`specgen --help` prints the current command-line summary, and
`specgen --version` prints the installed version and source revision as
`specgen 0.70.2 (git <commit>)`. A source archive without Git metadata can set
`BEMAN_SPECGEN_GIT_COMMIT` explicitly when it is configured; otherwise the
revision is reported as `unknown`.

### Saved IR compatibility

Newly emitted item nodes use `item-v4` for ordered description bodies and
explicit coverage metadata. Updated renderers still read `item-v3`, `item-v2`, and the earlier `item` nodes
with paragraph/list/table slots. Older renderers reject `item-v4`, so saved
wording cannot disappear through unknown-field skipping. Regenerate saved IR
when moving to the new writer. The prose inline tags `placeholder`,
`oldconcept` and `raw` are new; an older renderer reports a document containing one as
unreadable rather than dropping the text, and so does one holding a span of
the kinds `math` or `ordinal`. A code inline's `math` flag is an added field:
an older renderer skips it and writes the mathematics inside a `\tcode`. A
list item that holds blocks after its paragraph is written as an object
(`{"text": [...], "blocks": [...]}`) where every other item is the array of
inlines it always was, and an older renderer rejects it. A table's
`floattable` field is added: an older renderer skips it and writes a
`lib2dtab2`. A table of any number of columns is a block of a kind of its own,
`general-table`, which an older renderer rejects. A block's `opens_paragraph` is an
added field, which only the draft importer sets: an older renderer skips it and
writes the block in the paragraph before it, so the words are all there and the
paragraph numbers after it are one lower.

### Section prose

A prose-only `//!` or `/*! */` block separated from declarations belongs to
the current section. It can contain authored `\item` lists, followed by resumed
prose. Blank decorated lines separate its numbered paragraphs. It stands
where it is written among the section's items: a paragraph between the
`\rSec` and the first item opens the section, even when the items are
out-of-line members, which otherwise take their order from the class.
A detached block outside every section reports an error. Inside a bounded
header synopsis, detached prose follows the assembled synopsis alongside the
classes' own descriptions. Labelled description elements require a
declaration, or `\itemdescr`
([A description with no declaration](#a-description-with-no-declaration)).

## Explicit constraint coverage

The drift validator recognizes boolean assertions, same-type prose, and local
`Let` bindings. When an opaque implementation predicate is stated only in
prose, acknowledge its correspondence on the authored element:

```cpp
//! \constraints
//! \covers !detail::is_in_place_type<remove_cvref_t<F>>
//! \item `remove_cvref_t<F>` is not a specialization of `in_place_type_t`.
```

`\covers` belongs to the current normative Constraints or Mandates element, or
names the element it is about (`\covers constraints P`). Beside `\asdraft` that
element is the inherited one. On an item without it, the claim says the item's
other wording states a derived conjunct, which then leaves the derived element.
On a class definition, `\covers mandates P` says that the class's leading
prose stands for the paragraph derived from its `static_assert`s.
Its argument names one derived predicate; a leading `!` claims negative
polarity. It does not render. Each claim must match exactly one derived
conjunct, and typos, duplicate or ambiguous targets, and wrong polarities are
Errors. A recognizable contradiction in the authored wording still warns.
Unrelated conjuncts still require coverage. Saved IR preserves these claims;
readers predating `item-v4` reject the item visibly.
