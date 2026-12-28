# Slices of the working draft

Each `.slice` file here is a run of lines copied unchanged from the C++ working
draft (`source/utilities.tex`, at the commit named in the file's first comment
line). They are the inputs of the draft importer's tests: the corpus is
hermetic, so a checkout of the draft is never needed to run them.

Updating one is a deliberate act: copy the same stable name's lines from a newer
draft, and let the importer's goldens show what moved.

The extension is `.slice`, not `.tex`: these are not this project's own LaTeX, and
the repository checks keep paper files out of the tree.

`bare.itemdescr.slice` is the exception: a class made up for the cases of a
description with no declaration.

`see.below.order.slice` is another: a class made up for the case of the order
of the items that are not C++ among the definitions.

`bare.requirements.slice` is another: requirements made up for the case of a
subclause with descriptions that no declaration stands before and no class.
