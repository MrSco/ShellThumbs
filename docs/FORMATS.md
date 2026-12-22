# Supported Formats Specification & Coverage Matrix

This document provides a comprehensive reference of all file formats supported by **ShellThumbs**, including Shell Thumbnail Provider (`IThumbnailProvider`), Shell Preview Handler (`IPreviewHandler`), and engine capabilities.

> **Format Statistics**: **172** primary formats | **636** developer code & script extensions.

## 3D Models & Mesh Formats

Hardware-accelerated Direct3D 11 viewport, real-time lighting, bounding-box centering, and interactive orbit.

| Extension | Format Display Name | Thumbnail | Preview Mode |
| :--- | :--- | :---: | :--- |
| **`.obj`** | Wavefront 3D | ✅ Yes | Interactive 3D |
| **`.glb`** | glTF 2.0 Binary 3D | ✅ Yes | Interactive 3D |
| **`.gltf`** | glTF 2.0 3D Model | ✅ Yes | Interactive 3D |
| **`.fbx`** | Autodesk 3D | ✅ Yes | Interactive 3D |
| **`.stl`** | 3D Stereolithography | ✅ Yes | Interactive 3D |
| **`.3mf`** | 3D Manufacturing Format | ✅ Yes | Interactive 3D |
| **`.ply`** | Stanford Triangle 3D | ✅ Yes | Interactive 3D |
| **`.dae`** | COLLADA 3D Asset | ✅ Yes | Interactive 3D |
| **`.3ds`** | Autodesk 3D Studio | ✅ Yes | Interactive 3D |
| **`.blend`** | Blender 3D Project | ✅ Yes | Interactive 3D |
| **`.usd`** | Universal Scene Description | ✅ Yes | Interactive 3D |
| **`.usdz`** | Universal Scene Description | ✅ Yes | Interactive 3D |
| **`.amf`** | Additive Manufacturing File | ✅ Yes | Interactive 3D |
| **`.ms3d`** | MilkShape 3D Model | ✅ Yes | Interactive 3D |
| **`.flt`** | OpenFlight 3D Scene | ✅ Yes | Interactive 3D |
| **`.skp`** | SketchUp 3D Model | ✅ Yes | Static Preview |
| **`.max`** | Autodesk 3ds Max Scene | ✅ Yes | Static Preview |
| **`.c4d`** | Cinema 4D Project | ✅ Yes | Static Preview |
| **`.3dm`** | Rhino 3D Model | ✅ Yes | Static Preview |
| **`.wrl`** | VRML 3D World | ✅ Yes | Interactive 3D |

## CAD & Engineering Assemblies

Boundary representation, parametric entity wireframes, drawing previews, and compound OLE container streams.

| Extension | Format Display Name | Thumbnail | Preview Mode |
| :--- | :--- | :---: | :--- |
| **`.step`** | STEP 3D CAD | ✅ Yes | Interactive 3D |
| **`.stp`** | STEP 3D CAD | ✅ Yes | Interactive 3D |
| **`.igs`** | Initial Graphics Exchange (IGES) | ✅ Yes | 3D Wireframe |
| **`.iges`** | Initial Graphics Exchange (IGES) | ✅ Yes | 3D Wireframe |
| **`.dwg`** | AutoCAD Drawing | ✅ Yes | Static Preview |
| **`.dxf`** | AutoCAD Drawing | ✅ Yes | Interactive 2D |
| **`.dwf`** | Design Web Format | ✅ Yes | Static Preview |
| **`.dwt`** | AutoCAD Drawing Template | ✅ Yes | Static Preview |
| **`.sldprt`** | SolidWorks Part | ✅ Yes | Static Preview |
| **`.sldasm`** | SolidWorks Assembly | ✅ Yes | Static Preview |
| **`.slddrw`** | SolidWorks Drawing | ✅ Yes | Static Preview |
| **`.sldlfp`** | SolidWorks Library Feature | ✅ Yes | Static Preview |
| **`.ipt`** | Autodesk Inventor Part | ✅ Yes | Static Preview |
| **`.iam`** | Autodesk Inventor Assembly | ✅ Yes | Static Preview |
| **`.idw`** | Autodesk Inventor Drawing | ✅ Yes | Static Preview |
| **`.ipn`** | Autodesk Inventor Presentation | ✅ Yes | Static Preview |
| **`.par`** | Solid Edge Part | ✅ Yes | Static Preview |
| **`.psm`** | Solid Edge Sheet Metal | ✅ Yes | Static Preview |
| **`.asm`** | Solid Edge Assembly | ✅ Yes | Static Preview |
| **`.dft`** | Solid Edge Draft | ✅ Yes | Static Preview |
| **`.catpart`** | CATIA V5 Part | ✅ Yes | Static Preview |
| **`.catproduct`** | CATIA V5 Product | ✅ Yes | Static Preview |
| **`.catdrawing`** | CATIA V5 Drawing | ✅ Yes | Static Preview |
| **`.f3d`** | Autodesk Fusion 360 Archive | ✅ Yes | Static Preview |
| **`.fcstd`** | FreeCAD Document | ✅ Yes | Static Preview |
| **`.rvt`** | Revit Project | ✅ Yes | Static Preview |
| **`.rfa`** | Revit Family Architecture | ✅ Yes | Static Preview |
| **`.rte`** | Revit Template | ✅ Yes | Static Preview |
| **`.rft`** | Revit Family Template | ✅ Yes | Static Preview |

## Vector Graphics & Desktop Publishing

Native Direct2D SVG rendering, PDF page rasterization, encapsulated PostScript, and multi-page publishing metadata.

| Extension | Format Display Name | Thumbnail | Preview Mode |
| :--- | :--- | :---: | :--- |
| **`.svg`** | Vector Graphic | ✅ Yes | Static Preview |
| **`.ai`** | Adobe Illustrator Artwork | ✅ Yes | Static Preview |
| **`.eps`** | Encapsulated PostScript | ✅ Yes | Static Preview |
| **`.cdr`** | CorelDRAW Drawing | ✅ Yes | Static Preview |
| **`.indd`** | Adobe InDesign Document | ✅ Yes | Static Preview |
| **`.idml`** | InDesign Markup Language | ✅ Yes | Static Preview |
| **`.pdf`** | PDF Document | ✅ Yes | Static Preview |

## Raster Images, Animation & Creative Art Projects

Lossless decoders, high dynamic range imaging, layer projects, and multi-frame animation playback.

| Extension | Format Display Name | Thumbnail | Preview Mode |
| :--- | :--- | :---: | :--- |
| **`.psd`** | Photoshop PSD | ✅ Yes | Static Preview |
| **`.psb`** | Photoshop Large Document | ✅ Yes | Static Preview |
| **`.png`** | Portable Network Graphics | — | Animated Player (APNG) |
| **`.qoi`** | Quite OK Image | ✅ Yes | Static Preview |
| **`.pcx`** | Personal Computer Exchange | ✅ Yes | Static Preview |
| **`.wbmp`** | Wireless Application Protocol Bitmap | ✅ Yes | Static Preview |
| **`.gif`** | GIF Animation | — | Animated Player |
| **`.apng`** | Animated Portable Network Graphics | ✅ Yes | Animated Player |
| **`.kra`** | Krita Painting Document | ✅ Yes | Static Preview |
| **`.xcf`** | GIMP Image Document | ✅ Yes | Static Preview |
| **`.procreate`** | Procreate Artwork | ✅ Yes | Static Preview |
| **`.heic`** | High Efficiency Image Container | ✅ Yes | Static Preview |
| **`.heif`** | High Efficiency Image Format | ✅ Yes | Static Preview |
| **`.cur`** | Windows Cursor | ✅ Yes | Static Preview |
| **`.tga`** | Truevision Targa Graphic | ✅ Yes | Static Preview |
| **`.dds`** | DirectDraw Surface Texture | ✅ Yes | Static Preview |
| **`.hdr`** | Radiance High Dynamic Range Image | ✅ Yes | Static Preview |
| **`.exr`** | OpenEXR Image | ✅ Yes | Static Preview |
| **`.afdesign`** | Affinity Designer Document | ✅ Yes | Static Preview |
| **`.afphoto`** | Affinity Photo Document | ✅ Yes | Static Preview |
| **`.afpub`** | Affinity Publisher Document | ✅ Yes | Static Preview |
| **`.clip`** | Clip Studio Paint Document | ✅ Yes | Static Preview |
| **`.pdn`** | Paint.NET Image Document | ✅ Yes | Static Preview |
| **`.sbsar`** | Substance Archive | ✅ Yes | Static Preview |

## Documents, Office Suites & Digital Books

ZIP and compound document cover extractors, embedded OLE summary presentations, and EPUB/comic containers.

| Extension | Format Display Name | Thumbnail | Preview Mode |
| :--- | :--- | :---: | :--- |
| **`.docx`** | Microsoft Word Document | ✅ Yes | Static Preview |
| **`.xlsx`** | Microsoft Excel Spreadsheet | ✅ Yes | Static Preview |
| **`.pptx`** | Microsoft PowerPoint Presentation | ✅ Yes | Static Preview |
| **`.ppt`** | Microsoft PowerPoint 97-2003 Presentation | ✅ Yes | Static Preview |
| **`.dotx`** | Microsoft Word Template | ✅ Yes | Static Preview |
| **`.xltx`** | Microsoft Excel Template | ✅ Yes | Static Preview |
| **`.potx`** | Microsoft PowerPoint Template | ✅ Yes | Static Preview |
| **`.vsdx`** | Microsoft Visio Drawing | ✅ Yes | Static Preview |
| **`.vsdm`** | Microsoft Visio Macro Drawing | ✅ Yes | Static Preview |
| **`.xps`** | XML Paper Specification | ✅ Yes | Static Preview |
| **`.oxps`** | Open XML Paper Specification | ✅ Yes | Static Preview |
| **`.odt`** | OpenDocument Text | ✅ Yes | Static Preview |
| **`.ods`** | OpenDocument Spreadsheet | ✅ Yes | Static Preview |
| **`.odp`** | OpenDocument Presentation | ✅ Yes | Static Preview |
| **`.odg`** | OpenDocument Graphic | ✅ Yes | Static Preview |
| **`.ott`** | OpenDocument Text Template | ✅ Yes | Static Preview |
| **`.ots`** | OpenDocument Spreadsheet Template | ✅ Yes | Static Preview |
| **`.otp`** | OpenDocument Presentation Template | ✅ Yes | Static Preview |
| **`.otg`** | OpenDocument Graphic Template | ✅ Yes | Static Preview |
| **`.ora`** | OpenRaster Image | ✅ Yes | Static Preview |
| **`.epub`** | Electronic Publication (EPUB) | ✅ Yes | Static Preview |
| **`.cbz`** | Comic Book Archive (ZIP) | ✅ Yes | Static Preview |
| **`.xmind`** | XMind Mind Map | ✅ Yes | Static Preview |
| **`.sketch`** | Sketch Design File | ✅ Yes | Static Preview |
| **`.fig`** | Figma Design File | ✅ Yes | Static Preview |
| **`.xd`** | Adobe XD Project | ✅ Yes | Static Preview |
| **`.pages`** | Apple Pages Document | ✅ Yes | Static Preview |
| **`.numbers`** | Apple Numbers Spreadsheet | ✅ Yes | Static Preview |
| **`.key`** | Apple Keynote Presentation | ✅ Yes | Static Preview |
| **`.lxf`** | LEGO Digital Designer Model | ✅ Yes | Static Preview |
| **`.tilt`** | Tilt Brush Artwork | ✅ Yes | Static Preview |
| **`.wfp`** | Wondershare Filmora Project | ✅ Yes | Static Preview |

## Manufacturing, CNC & 3D Printing

Toolpath G-code trajectory renderers, slicer metadata extraction, resin printer masks, and laser project files.

| Extension | Format Display Name | Thumbnail | Preview Mode |
| :--- | :--- | :---: | :--- |
| **`.gcode`** | G-code Toolpath | ✅ Yes | Static Preview |
| **`.bgcode`** | Prusa Binary G-code | ✅ Yes | Static Preview |
| **`.nc`** | CNC Numerical Control Toolpath | ✅ Yes | Static Preview |
| **`.tap`** | Mach3 / CNC Toolpath | ✅ Yes | Static Preview |
| **`.gco`** | G-code Toolpath | ✅ Yes | Static Preview |
| **`.ngc`** | CNC Numerical Control Toolpath | ✅ Yes | Static Preview |
| **`.ufp`** | Ultimaker Format Package | ✅ Yes | Static Preview |
| **`.sl1`** | Prusa SLA 3D Print File | ✅ Yes | Static Preview |
| **`.sl1s`** | Prusa SLA 3D Print File | ✅ Yes | Static Preview |
| **`.makerbot`** | MakerBot 3D Print File | ✅ Yes | Static Preview |
| **`.ctb`** | ChituBox Resin 3D File | ✅ Yes | Static Preview |
| **`.cbddlp`** | ChituBox Resin 3D File | ✅ Yes | Static Preview |
| **`.photon`** | Anycubic Photon 3D File | ✅ Yes | Static Preview |
| **`.pwmx`** | Anycubic Mono X 3D File | ✅ Yes | Static Preview |
| **`.pwma`** | Anycubic SLA 3D File | ✅ Yes | Static Preview |
| **`.pws`** | Anycubic Photon S 3D File | ✅ Yes | Static Preview |
| **`.goo`** | Elegoo Resin 3D File | ✅ Yes | Static Preview |
| **`.lbrn`** | LightBurn Project | ✅ Yes | Static Preview |
| **`.lbrn2`** | LightBurn Project v2 | ✅ Yes | Static Preview |
| **`.crv`** | Vectric VCarve Project | ✅ Yes | Static Preview |
| **`.crv3d`** | Vectric Aspire 3D Project | ✅ Yes | Static Preview |

## Camera RAW Photography

Embedded full-resolution JPEG preview and WIC RAW sensor decode across all major camera manufacturers.

| Extension | Format Display Name | Thumbnail | Preview Mode |
| :--- | :--- | :---: | :--- |
| **`.cr2`** | Canon Raw Image | — | Static Preview |
| **`.cr3`** | Canon Raw Image v3 | — | Static Preview |
| **`.nef`** | Nikon Electronic Format | — | Static Preview |
| **`.arw`** | Sony Alpha Raw | — | Static Preview |
| **`.dng`** | Adobe Digital Negative | — | Static Preview |
| **`.orf`** | Olympus Raw Format | ✅ Yes | Static Preview |
| **`.rw2`** | Panasonic Lumix Raw | — | Static Preview |
| **`.pef`** | Pentax Electronic Format | — | Static Preview |
| **`.raf`** | Fujifilm Raw Format | ✅ Yes | Static Preview |
| **`.crw`** | Canon Raw CIFF Image | — | Static Preview |
| **`.srw`** | Samsung Raw Image | — | Static Preview |
| **`.3fr`** | Hasselblad Raw Image | — | Static Preview |
| **`.iiq`** | Phase One Raw Image | — | Static Preview |
| **`.x3f`** | Sigma Raw Image | ✅ Yes | Static Preview |
| **`.mrw`** | Minolta Raw Image | — | Static Preview |
| **`.kdc`** | Kodak Raw Image | ✅ Yes | Static Preview |
| **`.dcr`** | Kodak Digital Camera Raw | — | Static Preview |
| **`.erf`** | Epson Raw Image | — | Static Preview |
| **`.mef`** | Mamiya Raw Image | — | Static Preview |
| **`.mos`** | Leaf Raw Image | — | Static Preview |
| **`.nrw`** | Nikon Coolpix Raw | — | Static Preview |
| **`.sr2`** | Sony Raw Image v2 | — | Static Preview |
| **`.srf`** | Sony Raw Format | — | Static Preview |
| **`.rwl`** | Leica Raw Image | — | Static Preview |
| **`.gpr`** | GoPro Raw Image | ✅ Yes | Static Preview |
| **`.fff`** | Imacon/Hasselblad Raw Image | — | Static Preview |

## Typography & Font Specimen

Hardware DirectWrite specimen typography preview with pangram, character matrix, and metadata display.

| Extension | Format Display Name | Thumbnail | Preview Mode |
| :--- | :--- | :---: | :--- |
| **`.ttf`** | TrueType Font | ✅ Yes | Font Specimen |
| **`.otf`** | OpenType Font | ✅ Yes | Font Specimen |

## Tabular Data & Spreadsheets

High-speed virtualized tabular grid with dark theme, column width detection, and smooth scrolling.

| Extension | Format Display Name | Thumbnail | Preview Mode |
| :--- | :--- | :---: | :--- |
| **`.csv`** | Comma-Separated Values Table | — | Tabular Grid |
| **`.tsv`** | Tab-Separated Values Table | — | Tabular Grid |

## Markdown Documentation

GitHub Flavored Markdown (GFM) Direct2D typography engine with tables, code blocks, task lists, and color emoji.

| Extension | Format Display Name | Thumbnail | Preview Mode |
| :--- | :--- | :---: | :--- |
| **`.md`** | Markdown Document | — | Rich Document |
| **`.markdown`** | Markdown Document | — | Rich Document |
| **`.mdown`** | Markdown Document | — | Rich Document |
| **`.mkd`** | Markdown Document | — | Rich Document |
| **`.mkdn`** | Markdown Document | — | Rich Document |
| **`.mdwn`** | Markdown Document | — | Rich Document |
| **`.mdtxt`** | Markdown Document | — | Rich Document |
| **`.mdtext`** | Markdown Document | — | Rich Document |
| **`.rmd`** | R Markdown Document | — | Rich Document |

## Developer Source Code & Scripts (636 Extensions)

DirectWrite syntax-highlighted code preview engine with line numbers, dark/light theme, and monospace layout (`Preview Mode: Code Viewer`, `Thumbnail: —`).

### Programming Languages (552 Extensions)

`.abap`, `.acl`, `.action`, `.actionscript-3`, `.ad`, `.ada`, `.ado`, `.ahk`, `.ahk2`, `.angular-expression`,
`.angular-html`, `.angular-inline-style`, `.angular-inline-template`, `.angular-let-declaration`, `.angular-template`, `.angular-template-blocks`, `.angular-ts`, `.apache`, `.apex`, `.apl`,
`.apla`, `.aplc`, `.aplf`, `.apli`, `.apln`, `.aplo`, `.ara`, `.as`, `.asc`, `.asd`,
`.asdf`, `.asm`, `.astro`, `.axaml`, `.b`, `.bal`, `.ballerina`, `.batch`, `.bb`, `.bbx`,
`.bdf`, `.be`, `.berry`, `.bf`, `.bibtex`, `.biicode.conf`, `.bird`, `.bird.conf`, `.bird2`, `.bird2.conf`,
`.bird3`, `.bird3.conf`, `.blade`, `.blade.php`, `.bnf`, `.bnsh`, `.bnsi`, `.boot`, `.bpr`, `.brainfuck`,
`.bse`, `.bsl`, `.build.xml`, `.c`, `.c++`, `.c-objdump`, `.c3`, `.c3i`, `.c3t`, `.cadence`,
`.cairo`, `.cake`, `.cbl`, `.cblcpy`, `.cblsrce`, `.cc`, `.ccp`, `.cfc`, `.cfm`, `.cfml`,
`.clang-format`, `.clang-tidy`, `.chai`, `.chaiscript`, `.chapel`, `.chpl`, `.cil`, `.circom`, `.circomkit`, `.cjs`,
`.cl`, `.clar`, `.clarity`, `.clean`, `.clj`, `.cljc`, `.cljs`, `.cljs.hl`, `.cljscm`, `.cljx`,
`.clojure`, `.cls`, `.clue`, `.cmake.in`, `.cob`, `.cobcopy`, `.cobol`, `.codeql`, `.coffee`, `.conf.erb`,
`.coq`, `.cpp`, `.cpp-objdump`, `.cpy`, `.cql`, `.cr`, `.crystal`, `.cs`, `.csharp`, `.cshtml`,
`.csl`, `.css`, `.css.styl`, `.css.stylus`, `.cts`, `.cu`, `.cue`, `.cuh`, `.cwl`, `.cxx`,
`.cyp`, `.cypher`, `.d`, `.d-objdump`, `.dart`, `.dax`, `.dcl`, `.dds`, `.def`, `.delphi`,
`.dfm`, `.diff`, `.dircolors`, `.directory`, `.django`, `.djt`, `.dlang`, `.dns`, `.docker`, `.dpr`,
`.draco`, `.drools`, `.dso`, `.dst`, `.dylan`, `.ebnf`, `.ebuild`, `.eclass`, `.edn`, `.eex`,
`.elm`, `.emacs`, `.emacs.desktop`, `.emberscript`, `.eprime`, `.erb`, `.erl`, `.erlang`, `.es`, `.es6`,
`.ex`, `.exs`, `.f`, `.f#`, `.f03`, `.f08`, `.f77`, `.f90`, `.f95`, `.factor`,
`.fennel`, `.filters`, `.fnl`, `.for`, `.forth`, `.fortran`, `.fpp`, `.fr`, `.fs`, `.fsharp`,
`.fsi`, `.fsx`, `.fth`, `.ftl`, `.fun`, `.g4`, `.gd`, `.gdscript`, `.ged`, `.gedcom`,
`.gemspec`, `.gherkin`, `.gleam`, `.glsl`, `.gml`, `.gn`, `.gni`, `.gnuplot`, `.go`, `.golang`,
`.gp`, `.gradle`, `.groovy`, `.gsh`, `.gvy`, `.gyp`, `.gypi`, `.h`, `.h++`, `.hack`,
`.haml`, `.handlebars`, `.hask`, `.haskell`, `.hbs`, `.hh`, `.hjson`, `.hlsl`, `.hpp`, `.hs`,
`.hs-boot`, `.hsc`, `.htm`, `.html`, `.html.erb`, `.http`, `.hx`, `.hxx`, `.hy`, `.i`,
`.i7x`, `.icn`, `.idl`, `.ijm`, `.imba`, `.inc`, `.inl`, `.ino`, `.io`, `.ipp`,
`.irclog`, `.it`, `.j`, `.janet`, `.jav`, `.java`, `.jbuilder`, `.jinja`, `.jinja2`, `.jison`,
`.jisonlex`, `.jl`, `.jov`, `.jovial`, `.jq`, `.js`, `.jsonnet`, `.jsp`, `.jsx`, `.julia`,
`.jxr`, `.k`, `.kdl`, `.kix`, `.krl`, `.ks`, `.kt`, `.ktm`, `.kts`, `.kv`,
`.latex`, `.ldif`, `.leaf`, `.lean`, `.less`, `.lex`, `.lfe`, `.lhs`, `.libsonnet`, `.lisp`,
`.litcoffee`, `.livecodescript`, `.llvm`, `.lol`, `.lsl`, `.lsp`, `.lua`, `.luau`, `.m`, `.m2`,
`.m4`, `.make`, `.manifest`, `.map`, `.markdown`, `.matlab`, `.maxima`, `.mcfunction`, `.md`, `.mdx`,
`.mediawiki`, `.mel`, `.merlin`, `.metal`, `.mirc`, `.mjs`, `.ml`, `.mli`, `.mll`, `.mly`,
`.mm`, `.mma`, `.mo`, `.mojo`, `.monkey`, `.moon`, `.mq4`, `.mq5`, `.mqh`, `.mrc`,
`.ms`, `.mts`, `.mu`, `.mumps`, `.n`, `.nanorc`, `.nasm`, `.ncl`, `.ne`, `.nearley`,
`.neon`, `.netlogo`, `.nf`, `.nginx`, `.nginxconf`, `.ni`, `.nim`, `.nimble`, `.nims`, `.nlogo`,
`.npmrc`, `.nsh`, `.nsi`, `.numpy`, `.nunjucks`, `.nut`, `.ny`, `.octave`, `.odin`, `.opa`,
`.opencl`, `.openedge`, `.openscad`, `.p`, `.p6`, `.pac`, `.pan`, `.pas`, `.pascal`, `.patch`,
`.pawn`, `.pddl`, `.pegjs`, `.perl`, `.pfa`, `.pgsql`, `.php`, `.php3`, `.php4`, `.php5`,
`.phps`, `.phpt`, `.phtml`, `.pig`, `.pike`, `.pl`, `.pl6`, `.plantuml`, `.plot`, `.pm`,
`.pm6`, `.pod`, `.pony`, `.postcss`, `.pov`, `.powerquery`, `.powershell`, `.pp`, `.pq`, `.pqc`,
`.pql`, `.prg`, `.pro`, `.prolog`, `.prql`, `.ps`, `.pubxml`, `.pug`, `.pwn`, `.py`,
`.pyi`, `.pyp`, `.pyt`, `.python`, `.pyw`, `.pyx`, `.q`, `.qasm`, `.qml`, `.qs`,
`.qsharp`, `.r`, `.racket`, `.raku`, `.rakudoc`, `.rakumod`, `.raml`, `.rascal`, `.razor`, `.rb`,
`.rbbas`, `.rbt`, `.rc`, `.rhtml`, `.rkt`, `.rktd`, `.rktl`, `.rmd`, `.robot`, `.roff`,
`.rpy`, `.rq`, `.rs`, `.rsc`, `.ruby`, `.rust`, `.sas`, `.sass`, `.sbt`, `.sc`,
`.scala`, `.scaml`, `.scenic`, `.scm`, `.scpt`, `.scss`, `.sdc`, `.shader`, `.shen`, `.sieve`,
`.sig`, `.slang`, `.slim`, `.sln`, `.sls`, `.smali`, `.smalltalk`, `.sml`, `.sol`, `.solidity`,
`.sparql`, `.spec`, `.spin`, `.sps`, `.sqf`, `.ss`, `.st`, `.stan`, `.stata`, `.styl`,
`.stylus`, `.sv`, `.svelte`, `.svh`, `.swift`, `.systemverilog`, `.t`, `.tcl`, `.texi`, `.tk`,
`.toc`, `.tpl`, `.ts`, `.tsx`, `.tt2`, `.turing`, `.twig`, `.typ`, `.typst`, `.uc`,
`.ucls`, `.upc`, `.ur`, `.urs`, `.user`, `.v`, `.vala`, `.vapi`, `.vb`, `.vba`,
`.vert`, `.vhd`, `.vhdl`, `.vim`, `.vtl`, `.vue`, `.vy`, `.vyper`, `.wast`, `.wat`,
`.webmanifest`, `.wisp`, `.wren`, `.wt`, `.x`, `.x10`, `.xaml`, `.xc`, `.xdc`, `.xht`,
`.xhtml`, `.xi`, `.xjs`, `.xlf`, `.xliff`, `.xm`, `.xmi`, `.xml.dist`, `.xpl`, `.xproc`,
`.xquery`, `.xsp-config`, `.xtend`, `.xul`, `.xz`, `.y`, `.yang`, `.yawk`, `.yy`, `.zep`,
`.zephir`, `.zig`

### Command & Shell Scripts (27 Extensions)

`._emacs`, `.abbrev_defs`, `.applescript`, `.awk`, `.bash`, `.bat`, `.cmake`, `.cmd`, `.dockerfile`, `.el`,
`.fish`, `.gawk`, `.mak`, `.makefile`, `.nu`, `.ps1`, `.psd1`, `.psm1`, `.sed`, `.sh`,
`.shell`, `.tcsh`, `.tmux`, `.vbs`, `.vimrc`, `.wsf`, `.zsh`

### Configuration & Data (57 Extensions)

`.adoc`, `.adoc.txt`, `.asciidoc`, `.bib`, `.bicep`, `.conf`, `.config`, `.csproj`, `.ddl`, `.desktop`,
`.dockerignore`, `.dtd`, `.editorconfig`, `.env`, `.fsproj`, `.geojson`, `.gitattributes`, `.gitconfig`, `.gitignore`, `.gitmodules`,
`.gql`, `.graphql`, `.hcl`, `.ini`, `.json`, `.json5`, `.jsonc`, `.jsonl`, `.log`, `.mod`,
`.nix`, `.org`, `.plist`, `.plsql`, `.properties`, `.props`, `.proto`, `.reg`, `.ron`, `.rst`,
`.sql`, `.sqlite`, `.targets`, `.tex`, `.tf`, `.tfvars`, `.thrift`, `.toml`, `.txt`, `.vbproj`,
`.vcxproj`, `.xml`, `.xsd`, `.xslt`, `.yaml`, `.yml`, `.zon`
