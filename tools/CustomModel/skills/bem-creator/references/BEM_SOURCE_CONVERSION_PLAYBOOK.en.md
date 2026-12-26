# BEM source conversion playbook

> **Read through ‘End of document’ before you start.**
> AI assistants reading in chunks should resume at the last line and continue to the end marker before taking action. Later repair conditions, counterexamples and verification steps can change the decision you make from the initial inspection. A matching DDS filename, for example, can lead to a valid package with the wrong normal map.

Use this playbook to convert an EFMI or 3DMigoto source mod into a BEM package with a reviewable record. Work on a copy of the source directory. Preserve relative paths for active INIs, buffers, DDS files, HLSL and configuration. Use a separate workspace for edits, projects, candidate packages and reports. Deliver a `.bem` file with a record of the mappings, scope and losses.

**Task map**

| Question | Sections | What to record |
| --- | --- | --- |
| Where do I start and how strong is the evidence? | [§0 Evidence](#0-evidence-and-decisions) · [§1 Stages](#1-the-four-stages) | Inputs, entry, missing files and evidence levels |
| Which part is this and is its data complete? | [§2 Identity](#2-resource-identity-anchoring) · [§3 Integrity](#3-source-data-integrity) | Source, target, index ranges and gaps |
| How do meshes, bones and textures fit together? | [§4 Streams](#4-vertex-streams-and-mesh-structure-alignment) · [§5 Skinning](#5-skeleton-and-skinning) · [§6 Materials](#6-material-routing) | Vertices, weights and draw-to-material mappings |
| Which switches and animations can I keep? | [§7 States](#7-state-space) · [§8 Exclusions](#8-exclusion-boundary) | Reachable states, approximations and exclusion reasons |
| How do I verify and document the work? | [§9 Acceptance](#9-acceptance-and-disclosure) · [§10 Failures](#10-failure-categories) · [§11 Fields](#11-records-and-manifest-fields) | Readback, verified scope and missing evidence |
| What if automatic conversion fails? | [§12 Decisions](#12-when-to-gather-more-evidence) · [§13 Repairs](#13-assembly-scripts-and-repairs) | Reproduction steps, candidate repairs and retest results |
| Where do I check framework behavior or commands? | [Appendix A](#appendix-a-source-side-framework-reference) · [Flow card](#appendix-b-one-page-flow-card) · [Toolchain](#appendix-c-toolchain) | Confirm which tool and version apply |

Run `inspect` as described in the [source conversion guide](BEM_SOURCE_MOD_CONVERSION.en.md). Use `convert` directly for eligible static defaults. For detailed control of the states, create `project.json` and `payloads/`, then run `pack` on the project or `build` on an export task. Run `validate` on the file you actually wrote. See the [Creator Guide](BEM_CREATOR_GUIDE.en.md) and [format specification](BEM_FORMAT_SPEC.en.md) for commands and fields.

### 0.0.1 The work loop

1. **Gather evidence.** Follow each entry to the actual file, draw, native snapshot and consumer.
2. **Decide.** Give each mapping an L1–L4 rating from §0.2 and record the reason and uncertainty.
3. **Record.** Use the fields in §11 or document the gap and proposed remedy in the conversion record.
4. **Check.** Review the result of each stage. Set aside unresolved bindings while work continues on independent components. See §12 for trade-offs that need a decision.

---

## 0. Evidence and decisions

### 0.1 Structural checks and visual verification

A package that parses and passes two-sided offline validation only proves **structural validity**.
It does not prove **visual correctness**.

Many cases pass validation and still must be withdrawn:

- A donor material copied wholesale replaces parameters nobody listed; the picture changed but the
  format is legal
- One texture bound to a semantically opposite property (source `Lightmap` landing on native `_BumpMap`)
- The right DDS in the right slot, but that slot served a different purpose in the source

**Test**: after validation, answer "for every replaced draw, on what grounds does each material
property correspond to that source item". If that cannot be answered, the work is unfinished, not successful.

### 0.2 Inferences must be graded and traceable

Separate observed facts from inferences. For each inference, keep the source entry, possible targets, supporting evidence and remaining uncertainty.

| Level | Basis | Disposition |
| --- | --- | --- |
| **L1 exact** | Matching IB, vertex records or DDS surface bytes with confirmed usage | Record what was compared and the result |
| **L2 computed** | Unique, consistent result from native VB0 descriptors, full IB CRC, or mip CRC32C with a DX11 descriptor | Record method, inputs and matching record |
| **L3 semantic** | Several clues such as index count, material use, source names and author comments point to one target | Record reasons, uncertainty and the scope in §2.2 |
| **L4 assumption** | A name, one number or intuition leaves multiple plausible targets | Set this binding aside and list the missing evidence |

L3 is an acceptable endpoint, on one condition: **every link in the reasoning chain must be
reviewable by a third party.** "Inferred from character, colour space and the unique native material
slot" is reviewable; "should be the body normal" is not.

### 0.3 Case-level inference does not become a global rule

Inference may be reused across packages of the same character, series or author, with limits:

- Reusing a verified local mapping **within one conversion task** is fine (e.g. several outfits of
  the same character sharing one set of legacy component identities)
- Writing it into a **global alias library** is not, unless the alias itself reaches L1/L2

The reason is concrete: "the only remaining target" is only unique for that one case; `ps-t15` may
be a normal map in one package and a lightmap in another. **Promoting a case to a rule copies one
guess a hundred times.**

---

## 1. The four stages

Work through the stages in order for each resource. If one character lacks evidence, continue with independent resources and resume that mapping when the data becomes available.

### Stage zero. Inspect the source

List problems that static inspection can identify. Separate missing assets, unused declarations, suspected overruns and calls that need review.

By the measured distribution of the reference corpus, the largest failure class (46% of 48 failed
packages) is **physically missing source DDS**: an active INI declares `this = Resource_X` and the
file exists in neither the source package nor any sibling package of the same character. This
condition is fully mechanically decidable, yet was discovered by hand 22 times.

Triage answers four questions:

| Question | Criterion | Conclusion |
| --- | --- | --- |
| Any declared resource whose file does not exist? | Check every `[Resource*]` `filename` on disk | See the three-tier classification below |
| Missing resources that **nobody uses**? | Does the name appear on a draw path: `ps-tN`, `this`, `vbN`, `ib` | Unused = template residue, harmless |
| Does any index draw exceed buffer capacity? | `max(first_index + count) × stride` vs file size | Report the fact; repairability per §3.1 |
| Which family does the entry belong to? | `TextureOverride_(EntryPoint_)?ComponentN` / `..._HASH_N_N` / `LODN.HASH_N_N` | Decides whether the standard pipeline applies |

**"Missing" must be split into three tiers.** Lumping them together kills packages that could be done:

1. **Referenced on a draw path** → real blocker. Visual output is lost.
2. **Referenced only through a framework namespace** (`Resource\RabbitFx\Diffuse = ref ...`) → grade in
   three steps, in this order:
   - **Does the name carry an identity?** The `Resource-<hash>-<n>-<slot>` form plus a `hash = <hash>`
     TextureOverride in the same package means it references a game texture by name. 142 of the 250 such
     absences across the corpus are this case, and they coexist with successful conversions — **do not
     hunt for a donor in sibling packages**; resolve the identity instead.
   - **Otherwise read the slot name** (table in A.3): `Diffuse`/`Normalmap`/`Lightmap` carry baseline
     data, so a missing file there means the material lost a base map and is a blocker;
     `GlowMap`/`FXMap`/`Rainmap`/`DiscardMap` are extra channels and drop to a warning only when the
     conversion explicitly abandons that channel.
   - **When the slot is unreadable too**, fall back to the role word in the filename (`-NormalMap.dds`
     and such). That is weak evidence and the record must say the role came from the filename, not a slot.
   One successful package in the reference corpus carried 40 such absences and still completed — but that
   is a result of slots being abandoned or identities being derivable from the name, not proof that
   framework slots are harmless by nature.
3. **Referenced by nobody** → harmless. SSMT-generated exports routinely leave dozens of template
   resource blocks whose files were never written.

Two more easy misjudgements:

- **`TextureOverride_TextureN` is a texture-slot override.** The historical sample contained 3388 such sections and two Component families with 2310 and 1747 entries respectively. Count them separately.
- **`Resource_..._IB` need not be named `_index`.** The criterion for an index buffer is "bound by
  `ib = ref`", not its name.

**CrossIB invalidates the IB check**: when a section contains `CustomShader_ExtractCB1` /
`RecordBones` / `RedirectCB1`, later draws consume indices redirected from elsewhere and `ib = ref X`
no longer bounds them. Without excluding this, a 2178-index buffer is reported as needing 240756.

Tool: `python scripts/bem_triage.py source` (see Appendix C).

### Stage one: identity — "which thing in the game does this source data correspond to"

Exit condition: every source entry (component, hash, legacy IB) lands on a specific native
component / mesh / material slot, and the grounds can be stated.

Common misjudgements:

- Guessing identity from the `ComponentN` number. The number is the author's own labelling and has
  no relation to in-game component numbering.
- Guessing from mesh names. Something called `body` in the source is not necessarily the native body.
- Guessing from appearance. A noise map is not an effect map because it looks like noise.

### Stage two: scope — "which parts come in, which are declared excluded"

Exit condition: every source feature has a disposition: carried / hidden / excluded (with reason) /
failed (with the gap).

Common misjudgements:

- Handling only the default state. Every reachable state in the outer directory must be covered, or
  a folding reason explicitly declared.
- Using "exclusion authority" to absorb things that are not understood. Authority covers explicitly
  listed items only, never "I could not figure it out".
- Deleting required data as if it were an effect (see §8).

### Stage three: expression — "which version, which mechanism"

Exit condition: BEM version and mechanism chosen, state count within limits, no mutually exclusive
constraint triggered.

Common misjudgements:

- Expanding into N separate appearances on the first attempt instead of using conditional draws.
- Using a morph parameter to carry animation and also binding a manual slider to it (they overwrite each other).
- Not declaring a required capability, so an older parser rejects the package outright.

---

## 2. Resource identity anchoring

### 2.1 Order of evidence

From cheapest to most expensive; stop as soon as one hits.

1. **Query existing catalogs**: character catalog, approved alias library, native mip identity scan.
   Reuse an exact entry instead of redoing a large geometric comparison.
2. **Compare bytes**: source IB vs native IB, source DDS surface vs native mip, source VB stream vs
   native stream. Byte equality is the strongest evidence; one comparison settles it.
3. **Compare geometry**: position-triangle overlap count, unique position count, index range.
   Compare the **position set**, not vertex order — authors routinely reorder vertices.
4. **Compute descriptors**: recompute VB0/IB default descriptors from the native snapshot, or
   recompute texture identity from mip CRC32C + DX11 descriptor. A hit requires **uniqueness with no conflict**.
5. **Reuse across packages**: legacy entries already at L1/L2 in other packages of the same character
   may be borrowed. Cross-generation mapping (old mesh → current mesh) depends on this most.

### 2.2 When an inference may be booked

Three conditions must hold together:

- The direction is unique (no second plausible target)
- The reasoning chain is reviewable (the grounds can be written down)
- The conclusion will not spread as a general rule

If one is missing, downgrade: keep the candidates, record the failure, state the recovery condition
(what evidence would unlock it).

### 2.3 Forbidden matching methods

| Forbidden | Why |
| --- | --- |
| Matching by `ComponentN` number | Unrelated to in-game numbering |
| Matching by resource file name / material name | Same names across components are common, and authors rename and misspell |
| Matching by index count alone | Many distinct meshes share an index count |
| Falling back to "the remaining slot" | The remaining one is not necessarily it; twin meshes (brows / lashes) mapping two source entries to one component are common, and remainder elimination misses the real target |
| Asserting identity from image similarity | Byte equality only proves "the replacement image is the same", not "the original triggering resource is the same" |
| Filling gaps from neighbouring files or reused pixels | A missing source file cannot be substituted with a similar image |

### 2.4 A recurring trap: same name is not the same thing

Same material name bound across components, same path with different bytes, same bytes serving
different purposes — all three occur in real data. The criterion always returns to the
**consumer**: which draw, which material slot, samples this property. No consumer, no identity.

---

## 3. Source data integrity

This chapter is the easiest to misjudge. IB/VB overruns in source Mods are very common, but
**not all overruns are the same**, and the handling differs completely.

### 3.1 The four overrun criteria

Identify the index buffer (IB) and vertex buffer (VB) the draw actually consumes. For a standard draw, available indices equal `file bytes / index width - first_index`. Read the width, 2 or 4 bytes, from the declaration. Verify the source and layout first if the byte count is misaligned, the start exceeds capacity or a cross-buffer redirect is involved.

| # | Check | Interpretation |
| --- | --- | --- |
| 1 | Location of the gap | Distinguish a request past the end from a gap in the middle. The latter usually needs the original data |
| 2 | Remaining triangles | Check complete groups of three indices and verify each index plus base vertex against the vertex streams |
| 3 | Topology and boundaries | Count edges used by one triangle and compare with the original mesh. Hems, seams and open surfaces can naturally have many boundary edges |
| 4 | A matching surplus in a neighboring draw | Equal differences suggest swapped counts. Confirm the original ranges, materials, offsets, triangle ownership and shared buffers |

### 3.2 Disposition tree

```text
Requested range exceeds the IB
├─ Unknown source or width → inspect declarations and redirects first
├─ Missing middle, bad indices or misaligned vertices → preserve input and list needed data
├─ Suspicious edges → compare geometry with this component in neighboring states
├─ Two confirmed swapped counts → correct those two declarations in a working copy
└─ Extra request at the end with intact triangles → compute a safe count per §13.2
    Record original first index, requested and available counts, retained range and visual impact
```

Change only verified draw declarations. Adjusting the count cannot recover missing triangles. Check the result in the game.

### 3.3 Errors in the source itself

Source INIs and scripts contain many author mistakes. Recognising them is normal conversion work,
not guessing:

| Error type | Recognition | Repair principle |
| --- | --- | --- |
| Hash typo | That hash's index count / geometry does not match the declared component, while another entry on the same character matches exactly | Retarget per geometric evidence, keeping the author's intent explicable |
| Wrong segment count | The requested count equals exactly the length of an earlier segment (usually one segment counted twice) | Change only the in-memory draw count, never the file |
| Misspelled resource name | References a resource name that does not exist, while exactly one near-identical defined name exists in the same file | Repair against the actual file on disk, note it in the report |
| Misspelled keyword | e.g. `skip` written as `ski`, turning "hide" into "self-draw once then keep drawing" | **Do not repair it to `skip`.** The real behaviour is two draws; reproduce it faithfully |
| Undeclared resource | Calls an IB/VB resource never declared, while the same package holds exactly one named buffer that fits | Read it from the same package, noting that this restores author intent and does not assert the source ran as written |
| Injected advertising | Download-page / banner lines inside source files | Scrub only in the adaptation copy, never run source scripts |

**The misspelled-keyword case needs care**: the instinct is "obviously a typo, change it to `skip`",
but that discards one real draw and yields a package missing a whole appearance layer.
**Reproducing the erroneous behaviour faithfully is closer to the source's intent than correcting
the author.**

### 3.4 When to call it a missing source file

When the required DDS/mesh simply does not exist in the source snapshot, it is unrepairable. Key points:

- The file the resource path points at does not exist (as opposed to failing to parse)
- No sibling package of the same character carries it either
- The native property it corresponds to has been located; only the author's version is absent

Record this as "missing source file + the consumer property that was located", not as "identity
unknown" — the former tells the author to supply a file; the latter makes people think more
investigation is needed.

---

## 4. Vertex streams and mesh structure alignment

### 4.1 Three cardinality relations

| Relation | Typical case | Handling |
| --- | --- | --- |
| **One to one** | One source mesh replaces one native component | Direct mapping; verify stream layout and index range |
| **One to many** | One source draw must feed several native material slots | Classify triangle by triangle into target slots; never dump the whole block into one slot |
| **Many to one** | Several source entries point at one native component | Common for twin meshes (brows / lashes, hair segments). Confirm the index ranges do not overlap, then decide which to keep or replace |

**One-to-many is the easiest to get wrong**: when a single draw covers two materials, guessing the
split point from material names will always fail. The correct method is to assign every triangle to
one native submesh by **vertex position**, producing an unambiguous classification. If any triangle
falls in both, the mapping direction is wrong — go back and recheck identity.

### 4.2 Splitting merged meshes

Authors often merge several parts into one mesh while the native side keeps them separate. Criteria:

- Compare index counts and triangle counts against the sum of both sides
- Use the position sets to decide which vertices belong to which block
- Each split block must match the boundary of a native submesh

After splitting, **verify bone weights block by block** — a merged mesh mixes weights across parts,
and a wrong boundary yields wrongly bound parts.

### 4.3 Multiple sections on one hash

When two source sections declare the same hash and there is no `match_index_count` to distinguish
them, they must not be assigned by section order. Criteria:

- Each section's index count → which native submesh segment it corresponds to
- Section-name suffixes are **not** runtime matching conditions and cannot be used as grounds
- Each section's own conditions (which one hides, which one draws) must be reproduced as well

### 4.4 Stream layout

- Compare stream count, attributes, offsets, stride and actual vertex counts with the native layout. Each stream must describe the same number of vertices. Check index and morph references and export the actual count.
- BEM 1.2 and later can retain `Float32×4 + UInt32×4` for a 32-byte skin stream. Convert to `UNORM16×4 + UInt8×4` for a 12-byte target and check weight error and index range. See §5.1 for rigid skinning.
- Aliases such as `vb3 = vb0` hold only when vb0 is already bound, and the three streams must still
  be validated separately
- When an attribute such as UV1 is missing, **do not invent it**. State the absence and that the
  visual impact is unverified

---

## 5. Skeleton and skinning

### 5.1 Palette capacity

Count the bones each mesh actually uses and check its layout. Rigid 4-byte and weighted 12-byte streams use UInt8 indices in 0–255. A 32-byte stream uses UInt32 indices. Authoring tools still check a 256-entry palette per mesh. The runtime can accept larger tables when the layout and references support them. There is no additional 120-slot requirement. Remove unused entries and remap first. Split only where real receivers support it, and never truncate indices.

### 5.2 Group offsets in merged skeletons

Sources use one global bone numbering; the native side has a separate palette per component. Conversion:

1. Find the group sizes and group offsets the source provides (or derive them from weight references)
2. Map global numbering to in-group numbering per group
3. Map in-group numbering to native bone names
4. Verify per vertex that the total weighted references match the source (a strong check: a mismatch
   means a group was missed)

When the source does not give a bone-name order, the in-group order is an L3 inference and must be labelled.

### 5.3 Zero-weight slots

It is common for a source vertex to carry a bone index in slot 4 with a weight of exactly 0. Criteria:

- Weight exactly 0 → the index is inert, may be zeroed
- Weight non-zero → the index is a real binding, must not be touched

**Change only inert slots, never any non-zero weight.** This is a different matter from "guessing bone
correspondence"; do not conflate them.

### 5.4 Skeleton table shifts across versions

When a game update inserts a secondary bone into the middle of a character's bone table, every bone
index **≥ the insertion point** in Mods extracted from the older version is shifted by one. This is
not the author's mistake; it is a generational break.

Recognition:

- Extremities such as toes or head are "pulled" toward the torso (bound to an arm or toe instead)
- Hair, horns and accessories fly through the air
- Comments in the source INI like "add 1 above index N" (the author was patching it at runtime with
  a compute shader on PC; the fix does not survive extraction)

Repair: remap the shifted range **top-down** (move high indices first, to avoid overwriting). With an
insertion point at 60, the range [60, 66] must be remapped starting at 66→67 and working downward.

**This only occurs on specific characters' specific bone tables** and must not be applied elsewhere.
The currently known case is **Yvonne**'s coat table (`cloth_01`, where a secondary bone
`Bip001_R_UpperArm_tz_minus` was inserted at position 60), shifting every index ≥60 by one: the left
toe bound to the right upper arm, the head horn and hairband bound to the right toe, the right calf
and foot displaced along with it. Whether other characters are affected requires comparing bone
counts and source versions individually; never apply the same remap because "it looks shifted".

### 5.5 Runtime bone redirection is not an effect

When the source extracts CB1 with a compute shader, records bones, and redirects per part offset
(common in cross-IB drawing), that is **core draw-path machinery**. Deleting it does not remove "one
effect"; the mesh skinning breaks or disappears.

Criterion: does this shader supply bones/matrices to later draws? If yes, it cannot be deleted. If it
only changes appearance and supplies nothing, it may be an excludable effect.

---

## 6. Material routing

This chapter has the highest error density. Most "package loads but looks wrong" cases live here.

### 6.1 Six hard rules

1. **Check the target material's own texture table before using a donor.** The target native
   material may already hold the same-named textures and slots. Borrowing someone else's whole
   material at that point replaces parameters nobody listed.
2. **A donor is a whole-material copy, not per-item override.** Using another component's material
   makes that entire material (including parameters you never intended to change) take effect.
   Either accept it or fill in every item.
3. **Same material name across components must be bound per draw, not replaced globally by name.**
   When two components share a material name but need different textures, a global replacement
   bleeds one into the other.
4. **Check texture consumers for every `keep` component.** Replacing only the main mesh and leaving a
   neighbouring component on `keep`, while that component consumes exactly the texture being
   rewritten → the effect silently misses. Either replace it too with the same texture, or record
   the non-coverage explicitly.
5. **Same bytes ≠ same semantics.** Two images can be byte-identical and still play different roles in
   that material. The criterion is the property name and the draw binding, not the file content.
6. **Slot residue must be suppressed explicitly.** When the native material carries emission, clear-coat
   mask and similar slots, a replacement draw binding only D/N/P makes the renderer fall back to
   sampling those residues, producing inexplicable teal-green metallic reflections or self-illumination.
   Either disable the channel via keywords or weights, or bind a 1×1 pure-black placeholder.
   The typical case is **Si's coat** (`M_actor_jsspsi_cloth_01`): that material carries `_EmissionMap`
   (`T_actor_jsspsi_cloth_01_E`) and `_ClearCoatMask` (`T_actor_jsspsi_cloth_03_M`), and the PC side
   clears them with `ps-t13 = null` / `ps-t20 = null`. After conversion to BEM those two slots are
   sampled again, making the coat and sleeves flash a harsh teal metallic sheen under strong light or
   at certain angles. Suppression restores it.

### 6.2 Error pattern library

| Symptom | Root cause | Investigation |
| --- | --- | --- |
| A part changed colour without a texture swap | Whole-material donor brought in extra parameters | List every property of the donor material and compare item by item |
| Two parts bleed colour into each other | Global replacement by material name | Bind per draw instead |
| Face replaced but brows still use the old texture | `keep` component with a missed consumer | Find which draws sample that texture |
| Normals / lighting completely wrong | Property semantics mismatched (`Lightmap` ↔ `_BumpMap`) | Check each source shader slot against native properties; never go by file name |
| Metallic / teal sheen under strong light | Native clear-coat or emission slot residue | Disable the channel or use a black placeholder |
| Transparency became opaque | Blend factors not expressed | base colour alpha + blend keyword + depth write |

### 6.3 The boundary of `ps-t*` to native property mapping

Sources write textures into register slots like `ps-t13`, `ps-t18`; BEM uses named material
properties. This mapping has **no general rule**:

- Different packages of the same character may point the same slot at different properties
- Different authors of the same series may swap normal and light maps
- Without compiled shader reflection or an in-game capture, only an L3 inference supported by three
  things at once is possible: source naming, already-proven packages of the same character, and the
  unique native material slot

**Therefore: infer per package, label per package, never promote to a global rule.**

**One exception, and it only settles half the question**: when the slot is defined by a framework the
mapping is definite — `Resource\RabbitFX\Diffuse` and its siblings are property declarations (see A.3),
no inference needed. But keep the two levels apart: the framework saying "`t70` carries Diffuse" does
**not** mean "the BEM native material has a property called Diffuse". The first is the source's
vocabulary; the second still has to be checked against the donor's native slot.

Two further cases must be recognised separately:

- **`ps-tN = null` (explicit slot clearing)**: BEM's material override has no "clear a texture slot"
  capability. Either achieve an equivalent through keywords/weights, or record an honest failure.
  This is not something arithmetic can route around.
- **`ps-t` writing pixels with no named property**: the source is changing a slot the native material
  has no name for. Find the consumer first; if there is none, it is a failure.

### 6.4 Multiple materials on one submesh

When a native submesh carries two materials and the source has a single draw segment, BEM must emit
two draw segments replaying the same index range. The pass count usually cannot be confirmed by
in-game capture, so it is a limitation that must be recorded. Never claim material equivalence
merely because "the format can express it".

---

## 7. State space

### 7.1 Count reachable states correctly

Read `state_method` in the `bem_state_probe.py` result. `integer-cycles` starts at the declared defaults and follows linked values and key conditions. `candidate-product` lists potential combinations only. Investigate `STATE_REACHABILITY_UNKNOWN`. `requested` identifies a single `--state` check. Review external assumptions, excluded UI controls and `state_space_truncated` before reporting coverage.

1. **A persistent key's initial value may not be in the enumeration loop.** The source INI saves the
   last value; the initial value may be a position the loop never produces. Miss it and a whole block
   of states disappears.
2. **One key can change multiple saved values.** Check initial values, switch conditions, interactions and valid ranges. Exclude mutually exclusive states.
3. **Compute an upper bound, then check reachability.** Five independent groups with 3, 5, 6, 9 and 5 choices give an upper bound of 4050. `available_when` and `selection_constraints` can change the reachable count. See §13.15.

### 7.2 When folding is allowed

| Case | Criterion | Disposition |
| --- | --- | --- |
| A key makes no visual difference within the chosen scope | Compare draw signatures state by state; identical | Fold, and state the reason in the report |
| A key only affects already-excluded content | All its effects fall inside exclusions | Fold, without inventing exclusions |
| A key only changes "whether a later key is available" (a lock key) | Two saved values draw identically | Fold |

**Folding requires comparison evidence.** Never fold because "it looks the same".

### 7.3 Organize conditional draws

- Select `keep`, `hide` or `replace` in `component_rules` for a whole part. Use `when` for individual draws that vary by state. Avoid zero-length draws.
- The 1.1 authoring budgets allow 64 groups, 16 choices per group and 512 candidates. Version 1.2 and later allow 64 groups, 64 choices per group and 4096 candidates. Count candidates separately from the 256 active draws per mesh in any valid state.
- Add another mesh where the geometry actually differs. Follow §13.15 to check that every valid combination selects exactly one candidate.

---

## 8. Exclusion boundary

This chapter decides "may this be deleted". The cost of deleting wrongly is far higher than not
deleting: deleting core drawing yields a broken model, while not deleting only carries a little
unused content.

### 8.1 Decision tree

```
may this source content be deleted?
├─ is it part of the chosen character's base appearance?
│   ├─ yes → cannot delete
│   │   (base mesh, base D/P/N/E textures, active bone/material programs, hand-drawn work carried by DrawMesh)
│   └─ no → continue
├─ does it supply data to the base drawing?
│   ├─ yes → cannot delete
│   │   (CrossIB bones, CB1 redirection, bone palette, RabbitFX inputs whose semantics are Diffuse)
│   └─ no → continue
├─ does it belong to an explicitly authorised excludable category?
│   ├─ unused LOD → Windows locks LOD0, Android world often uses LOD1. Verify each receiver first
│   ├─ omitted global rain or snow → list in excluded_features and global effect notes
│   ├─ pure real-time shader execution (no effect on static appearance) → may delete
│   ├─ author UI / notifications / advertising → may delete
│   └─ none of these → keep, or record failure
└─ cannot tell whether it is base appearance
    └─ find the consumer first. None found → record failure, do not delete
```

### 8.2 Three things that look like effects but must not be deleted

| Content | Why it cannot go |
| --- | --- |
| `DrawMesh`-style calls | Frequently carry the base hand-drawn work / base mesh, not an extra effect |
| RabbitFX `Diffuse` | This is **base colour**. Deleting it as a glow effect leaves a white model |
| Partial mip overrides | Replacing only some mip levels means the author cared about sampling results; it is not a negligible detail |

### 8.3 Animation, retargeting and position approximation

Identify what drives the motion. For a custom skeleton that should follow existing game animation, start with the [BEM 1.6 specification](BEM_V1_6_SPEC.md). Verify bone paths, source and target rest poses, bind matrices and animation mapping. Assess external programs, independent skeletal clips and physics separately.

Small periodic motions can use per-vertex position deltas baked into 1.3 morph frames and swept by a 1.5 clock driver. The following authoring limits apply to this approximation.

| Spec | Value | Consequence |
| --- | --- | --- |
| Frames per deformation channel | 2..64 | Source animation longer than 64 frames must be downsampled |
| Inter-frame evaluation | Linear interpolation | Sparser frames put the "straight line" further from the true arc |
| Waveforms | `pingpong`, `sine`, `jitter`, `sawtooth`, `step` | Check easing, holds and changes of speed |

**Six losses, by severity**:

1. **Volume collapse / joint creasing** — rotation should follow an arc; linear interpolation follows
   the chord. Large arm swings and elbow/knee bends thin the limb and self-intersect at the armpit and
   behind the knee.
2. **Frame count cut** — fast motion develops a stroboscopic feel; fine detail disappears.
3. **Lighting does not follow** — the spec is explicit: morph drivers move vertex positions only and
   never touch normals, tangents or UVs. After a turn, specular and shadow stay in the original
   orientation and shading appears "stuck" to the model. **This is a design boundary, not an
   implementation defect**, and no parameter routes around it.
4. **Bones do not actually move** — everything attached to bones fails: weapon sockets, ribbon physics,
   collision, ground contact.
5. **Timing curves go wrong** — beats like "hold three frames then burst" are lost. Sine-like
   waveforms come closest for ease in/out.
6. **Multiple animations compete** — drivers per package and bindings per driver are both limited;
   one motion consumes one driver.

**Criteria**:

| Source animation characteristics | Conclusion |
| --- | --- |
| Small motion, shape changes and no dependency on sockets | Try position morphs and check endpoints and intermediate poses |
| Time-varying material properties | Check `material_float`, `material_color` and `material_keyword` against the real shader. Texture panning requires a usable shader parameter |
| Large rotations, long movement, physics or sockets | Verify native retargeting first. If position approximation falls short, record which parts cannot be reproduced |
| External animation only | Confirm that the output has an actual effect before shipping an all-`keep` package |

**Check parameter ownership.** Verify manual values when the driver plays, pauses, finishes and stops. For a manual baseline with periodic motion, try separate parameters and check additive deltas on shared vertices. Split the affected ranges if needed.

**Another easily missed state semantic**: a driver has four states (stopped / playing / paused /
finished), and **only "stopped" releases the parameter**. Paused and "finished" both keep delivering
the frozen phase or the last-frame sample every frame, so properties and vertices stay put. A
one-shot animation therefore **freezes on its last frame** rather than returning to the original pose
— if the design intent is "push out then spring back", that is a job for an oscillating waveform, not
a one-shot one.

Finally, test the material keyword state after stopping a driver, particularly if the target shader enables it by default. Record the intended state and check the static override.

---

## 9. Acceptance and disclosure

### 9.1 Offline checks and in-game verification

`bem_tool.py validate` reopens the authored package and checks its structure and geometry. For explicit 1.4 resources, inspect the selection plan with `--platform windows-x64` or `--platform android-arm64`. Record which checks ran on each platform. At installation, the Windows manager checks the runtime selection and can retain usable components while reporting local errors. Review the authoring report separately before distribution.

| Proves | Does not prove |
| --- | --- |
| Package structure is legal, fields self-consistent | The picture matches the source Mod |
| Geometry and materials readable for the chosen state | Material property mapping is correct (all could be present yet semantically inverted) |
| Indices / vertices / textures in range | Bone animation is visually correct |
| Capability declarations match the version | Appearance of transparency, blending, shader effects |

So **offline validation is necessary, not sufficient**. Completion also includes the question from
§0.1: "on what grounds does this property correspond to that source item".

### 9.2 What must be disclosed

Every package report must carry at least:

- `render_verified` = false (when no in-game verification was done)
- `full_source_behavior_complete` = false (when any source behaviour is not carried)
- `excluded_features`: every actually excluded source feature, item by item — **omit when empty, never invent**
- The reasoning chain and uncertainty points of every L3 inference
- A separate marker field when global rain/snow or cross-character effects are not carried
- Out-of-scope content (backup LODs, effects on other characters, unverified pass counts)

In the historical sample, fields checked at registration reached 100% coverage. `excluded_features` and `limitations` reached only 84–89%, with 135 gaps found in one audit. Compare the source inventory with the conversion record, particularly the omitted features. State “none” if there were no exclusions.

### 9.3 Write, read back and publish atomically

Handle interrupted writes and failed validation separately. Stage a candidate on the same volume as the output, then replace the final file after validation succeeds. Preserve the source, previous accepted version and corresponding reports.

| Step | Tool behavior | What to check |
| --- | --- | --- |
| Atomic write | `bem_v1.atomic_write()` uses `mkstemp` and `os.replace` | Point it at a candidate in the workspace first |
| Payload deduplication | `write_package()` merges identical bytes and remaps indices, streams, textures, morph frames and package assets | Payload numbers in the saved manifest can change |
| Readback | `bem_projects.validated()` runs `read_package` and `check_geometry` | Compare component counts, actual references, affected looks and materials |
| Same-version rewrite | Write a second copy with the same writer in the workspace | Deduplication should be stable. Investigate compression changes separately across versions |

Use the following helper for custom builders. The supplied workflow in §13.1 already performs a readback. Supply `game_baseline` before writing a new package. Use `Builder.m` and `Builder.payloads` and account for payload renumbering when comparing the file with the in-memory model.

```python
import filecmp
import os
import tempfile
from pathlib import Path
from bem_projects import validated
from bem_v1 import write_package

def write_and_verify(builder, output: Path):
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as work:
        candidate = Path(work) / "candidate.bem"
        again = Path(work) / "rewrite.bem"
        builder.write(candidate)
        manifest, payloads = validated(candidate)
        for key in ("meshes", "textures"):
            if len(manifest[key]) != len(builder.m[key]):
                raise ValueError(f"READBACK: {key} count changed")
        if len(payloads) > len(builder.payloads):
            raise ValueError("READBACK: unexpected extra payloads")
        write_package(again, manifest, payloads)
        if not filecmp.cmp(candidate, again, shallow=False):
            raise ValueError("READBACK: inconsistent rewrite")
        os.replace(candidate, output)
    return manifest, payloads
```

When re-exporting old packages, identify the original game versions. The runtime accepts old packages without a baseline, treats them as current and skips historical repairs. Avoid guessing an unknown source version from the game currently installed.

### 9.4 Check registration against the files

If a batch of conversions runs for months across hundreds of packages, there must be one
**authoritative state**, and **it must not trust any self-reported number**.

Two designs from the reference corpus are worth copying:

1. **Reopen the actual package.** If the report lists 16777216 looks, establish whether that counts the Cartesian product, legal states or distinct draws. Recompute the corresponding quantity using §7 and §13.15.
2. **Withdrawal moves, never deletes.** Move the artifact to an archive area, keep the old report
   path, never `rm`.

Its limitation must also be acknowledged: **the ledger governs the moment of registration, not
afterwards**. In the reference corpus one "finished" artifact was later replaced with a 50 MB Windows
PE executable while the ledger still said success — correct at registration, never looked at again.

So **authoritative state + periodic independent audit** go together, not as alternatives. The audit
checks dimensions the ledger does not: is the file actually a BEM container, is the package ID
right, is the appearance count out of control, are the disclosure fields present.

### 9.5 Withdrawal

When a registered package is found to have a structural error (donor borrowed wrongly, property
semantics inverted, base content deleted as an effect), **withdraw rather than patch**:

- Move the package out of the finished directory, mark the ledger entry failed
- Keep the old package and report, state the withdrawal reason
- Regenerate candidates and go through the same validation

Patch-style fixes make "why is this package like this" untraceable, which is worse than failure.

---

## 10. Failure categories

Failure is not one state. Four classes, completely different recovery conditions; writing the wrong
class makes later work wasted.

| Class | Characteristics | Recovery condition |
| --- | --- | --- |
| **Missing source file** | The path points at a nonexistent file; the native property is already located | Author supplies the file; no further identity work needed |
| **Identity unproven** | Candidates exist but none reaches L1/L2, and several are possible | Needs native capture (DX11 descriptor, shader reflection, in-game frame) |
| **Capability missing** | The source behaviour is clear but BEM cannot express it (clearing a texture slot, bone channels, custom algorithms) | Wait for a format upgrade; or use a declared lossy downgrade |
| **Quality not deliverable** | Technically possible, but the downgrade degrades visibly | Not waiting on technology, a trade-off: accept the downgrade and declare it, or do not ship |

### 10.1 Common causes in the historical sample

The original record covers 551 packages and 48 failures. Counts in the table account for 43 of those failures. Percentages use all 48 as the denominator. The remaining five have no breakdown in this table.

| Root cause | Packages | Share | Key criterion |
| --- | --- | --- | --- |
| **Physically missing source DDS** | 22 | **46%** | Declared but absent, and no sibling package of the same character has it |
| Identity unproven | 8 | 17% | Hash has zero hits in the native index; never guess by ordinal |
| Source IB corrupt / overrun | 4 | 8% | Gap not at the end / remainder not whole triangles / open end |
| Cross-format machinery (CrossIB, CB1, compute shader) | 3 | 6% | Runtime bone hijacking, multi-stage redirection |
| Non-character object (prop / weapon / sheath) | 3 | 6% | Target absent from the character catalog |
| Runtime-generated material | 2 | 4% | Skin/makeup generated per pixel by a shader |
| Multiple characters in one package | 1 | 2% | A single target cannot express it |

Check missing files before time-consuming identity work. For older weapons and props outside a character catalog, review [explicit resources in 1.4](BEM_V1_4_SPEC.md) and [prop offsets in 1.6](BEM_V1_6_SPEC.md).

### 10.2 Recheck after a version change

Six records also mention older format limits. This label may overlap the table above. Recheck actual data after upgrading the tools before marking the issue resolved.

| Recorded issue | 1.1 authoring tools | What to recheck with 1.2 and later authoring tools |
| --- | --- | --- |
| One large texture | 64 MiB | 256 MiB per texture. Count all mip levels using the actual format. A 12800² single-level BC7 texture occupies about 156.25 MiB |
| 38 textures in one selection | 32 textures | Up to 64 textures, subject to the total budget |
| 1551 candidate draws | 512 candidates | Budget of 4096 candidates. Each mesh still has a 256-draw limit in any one valid state |
| 40 or 48 choices in one group | 16 choices | 64 choices |

Record the tool, version, affected field and measurement. Revisit missing-file cases when the data becomes available.

### 10.3 Reporting requirements

Every failure record must state "what would unlock this", concretely enough to go and look for. "Identity
unclear" is not a valid failure record; "`ps-t15` needs shader reflection to confirm its property and
draw range" is actionable.

Also: **state that this is the judgement as of the current version**. Every conclusion limited by
format capability needs a reviewable anchor (which limit, which spec section), or nobody will know
in six months whether to redo it.

---

## 11. Records and manifest fields

A decision must land in a concrete field, otherwise it was never made. This table maps each gate's
conclusion to its place in the manifest. Field definitions themselves are in the
[format specification](BEM_FORMAT_SPEC.en.md); this only says which conclusion goes where.

| Conclusion | Landing | Note |
| --- | --- | --- |
| Target component for a source entry | `appearances[].components[].target` in 1.0 or `component_rules[].target` from 1.1 | Use the target component ID. The `mesh` on a `replace` operation indexes the mesh table |
| Which target skeleton this source geometry uses | `meshes[].bones[]` | `component` + `index` + `name` must all agree |
| Index range of each draw segment | `meshes[].draws[]` `indices` payload + `count` | 1.1+ carries one payload per draw; `count` a multiple of 3 |
| Which material this draw uses | `draws[].material_component` + `material_slot` + `material_name` | All three must point at one donor native material slot |
| Which textures this draw uses | `draws[].textures` → top-level texture table | One draw must not reference the same item twice |
| Result of texture identity anchoring | Texture table `original_name` + `format` + `srgb` | `original_name` is the full name of the donor's replaced Texture object |
| State → choice | `option_groups[]` + `draws[].when` | Conditional draws beat expanding into N appearances |
| Shape key → continuous parameter | `parameters[]` + `mesh_deformations` | Position deltas are absolute offsets, interpolated per `tick` |
| Material override | `draws[].material_overrides` + `required_capabilities` | Declare `material-overrides-v1`; property names start with `_` |
| Versions and capabilities | `required_capabilities[]`, `game_baseline` | Verify capability declarations. Include `windows-x64`, `android-arm64` and `hotfix` in a new package's baseline |
| Multiple resources and skeletons | `target.resources`, `target.skeletons`, `target.components[].bind_space`, `target.prop_offsets` | Use explicit resources from 1.4. In 1.6, check skeletons, bind poses and prop offsets per resource |
| Why something was not done | Conversion record (not the manifest) | Must state what is missing, concretely enough to act on |
| Exclusion / hiding declarations | Conversion record (not the manifest) | Covers explicitly listed items only, never "could not figure it out" |

**The last row is the easiest to get wrong**: the manifest cannot express "why I did not do something".
Those conclusions belong in the conversion record shipped alongside the package. The absence of a
field does not mean the explanation is unnecessary.

## 12. When to gather more evidence

Pause the affected binding, record the gap and continue with independent work. In collaborative work, explain the candidates and consequences. During delegated conversion, apply evidence-backed repairs to a working copy and retest them. Keep originals and follow the user's explicit scope for unconfirmed substitutions, lost geometry or reduced texture quality. Delegating conversion alone does not authorize those losses.

| Situation | Risk | What the report must include |
| --- | --- | --- |
| Identity only reaches L4 ("it should be that one") | A wrongly bound texture builds, loads, and renders wrong — worse than a missing texture | Candidate list + exclusion reason per candidate |
| A missing DDS exists in no sibling package of the same character | Nothing can come from nothing; swapping donors needs authorisation | Missing list + searched scope (which packages, which directories) |
| IB overrun with none of the four repair criteria holding | A retry cannot restore triangles that do not exist | Capacity, requirement, missing index count, verbatim |
| Bone table over 256 and no offline remap possible | The spec requires refusal; no truncation, no automatic splitting | Source bone total + remapped table length |
| State space exceeds the enumeration budget | Missed states are silently missed; the report still looks complete | Key domain + enumerated count + budget ceiling |
| Material slot semantics cannot be confirmed | A donor replaces the whole material, including unlisted parameters | The slot + every known property on it + which evidence is missing |
| The source depends on runtime-only behaviour | A static INI cannot see the result; any conclusion is a guess | Which class of behaviour, in which section |

### 12.1 The last category needs special mention

One class of source behaviour **has no visible result in static text at all**: it is either computed by
a framework at runtime or decided by a shader on the GPU. Their shared signature — the source contains
only a "call" and its "parameters", never a "result".

The way to judge is to look at **where the called section is defined**:

- Defined inside the source package → read it as an ordinary command list; it can be read to the end
  (`bem_merge.py` locates effective sections. Check calls and runtime conditions separately)
- Defined in the loader's own library → read it per the library's semantics; those are definite
  (`references/efmi/` holds the originals)
- Defined in a third-party framework whose body is publicly obtainable → read it via the interface facts
  (A.3): slots and delegated draws both expand, but "the framework's slot name" is not "the native
  material property name"
- **Obtainable nowhere** → the channel's actual effect is unknowable. The only correct conclusion is
  "bindings unknown, cannot be read per draw", disclosed as such; never assume "it probably maps the slot
  onto some property"

None of the four may be papered over with "same name, same meaning": a similar name is not evidence.

---

## 13. Assembly scripts and repairs

Use existing tools first. If a custom step is necessary, write a reviewable Python script in the workspace. Treat sources as read-only and save candidates separately. Run the commands in this section from `skills/bem-creator/`, where `scripts/` sits alongside `references/`. The repository's full tool root is `tools/CustomModel/`. Quote paths containing spaces.

| Symptom or goal | Sections |
| --- | --- |
| Entry collisions, template differences and namespaces | §13.1, §13.7, §13.9 |
| Overruns, skinning and shared buffers | §13.2, §13.10, §13.11, §13.16 |
| Missing textures, sizes and materials | §13.3, §13.4, §13.6, §13.8, §13.12 |
| Missing catalog entries, states or shape keys | §13.5, §13.13–§13.15, §13.17 |
| Retesting and delivery | §13.18, §13.19 |

### 13.1 Example assembly script

This example targets a local skeleton that `component_auto.prepare()` can handle. It resolves the entry before feeding an in-memory `Overlay` to the reader. Unresolved duplicate sections can trigger `duplicate INI section` in `efmi_source.sections()`. Compare the effective behavior as explained in §13.7.

`bem_merge` expands includes, resolves namespaces and records ignored sections. Before flattening multiple documents into one dictionary, check name collisions and relative resource paths. These historical examples compare the two views.

| Package | Files | Live sections | Unique names | Namespace collisions | Entry-file view | Merged view |
| --- | --- | --- | --- | --- | --- | --- |
| 伊冯-围裙 | 1 | 134 | 134 | 0 | **raises on parse** `duplicate INI section: Constants` | matches `chr_0017_yvonne`, 11 entries |
| 伊冯-26W | 3 | 477 | 293 | **182** | **raises on parse** `duplicate INI section: Constants` | parses, then `SOURCE_IDENTITY` (no ComponentN base entry) |
| 弧光-02 | 1 | 99 | 99 | 0 | parses | parses; both report `CHARACTER_CATALOG` (catalog does not cover it) |
| 梨诺-颜色切换 | 1 | 274 | 274 | 0 | parses | parses; both report `CHARACTER_CATALOG` |

Resolving the entry made the first example readable. The second still lacked a base entry and the remaining two lacked matching catalogs. Record syntax, identity and missing catalog data separately.

**Choose a build route.** Run `python scripts/bem_project.py doctor` first. Pick one of these commands for the available evidence. Reuse the published package ID for an update. For new work record the generated ID.

```sh
python scripts/bem_assemble.py source --mode states --package-id author.work -o looks.bem
python scripts/bem_assemble.py source --recipe reviewed.json -o custom.bem
python scripts/bem_assemble.py source --mode default --ini mod.ini -o default.bem
```

1. **Scope the source.** The `states` route needs source-side builder modules and an extracted directory with one active ComponentN entry file and a local skeleton. For multiple active files, namespace crossings, buffer changes or a nonzero base vertex, trace the callers and build a reviewed recipe or editable project.
2. **Compare states.** The helper starts at the initial values and follows guards and linked cycle assignments. Compare `conversion.states` and `assumptions` to the source probe. Above the 64-look fixed format limit, use the composable rules in §13.5. Keep all reachable alternatives. A standalone converter can use a recipe or the default selection. Auto mode can choose that default when builder modules are unavailable. Read `conversion.mode` before claiming coverage.
3. **Check identities.** Legacy aliases require matching snapshot version, native mesh ID, component, name and original index count. Preserve global textures and dispatch statements for review. On missing files `--peer-root` can list candidates in the error report. Verify them under §13.3.
4. **Preserve creator settings.** Use the actual game baseline. Pass `--deformations` on the converter route if needed. Use `--patch patch.json` for a [project patch](BEM_PROJECT.md) or apply it to the initial output separately. Identify each draw and affected resource before changing a property.
5. **Review range errors.** Check the bound index buffer, width, first index and count for the active state. For `IB_TRUNCATION_NOT_ACCEPTED` follow §13.2. Only use `--accept-truncation` after the creator accepts the verified tail loss. Check each affected state and dropped count in `ib_repairs`.
6. **Read back.** Check `validated`, `readback`, `conversion` and `warnings`. Inspect defaults, alternatives, texture and skeleton data on the actual output. Offline validation leaves rendering unverified.

### 13.2 Pattern 1. Check the index range and correct draw counts

When `bem_triage.py` reports `INDEX_BUFFER_OVERRUN`, start with:

```bash
python scripts/bem_repair.py ib-audit source/Meshes/Component0_IB.buf --first 0 --count 54018 --stride 2
```

It reports `available_from_first`, `short_by`, `overrun`, `fixable`, `clamped_count` and
`dropped_triangles`. **Read the numbers before acting** — "it overruns" is not a diagnosis.

**Key correction: what you change is the draw's declared `count`, not the index buffer.** Earlier
documentation offered a `clamp_index_buffer()` that truncated the `.buf` to `len // stride` and wrote
a new file. That approach has three fatal problems:

1. **It ignores `first` entirely.** The overrun condition is `first + count > total`, where `total` is
   the buffer length. The indices available after `first` number `total - first`, not `total`.
   Truncating to `total` fixes nothing when `first > 0`.
2. **It shortens the buffer.** The buffer is a source asset; shortening it changes the payload's byte
   identity, and one `.buf` is usually shared by several draws — truncating for one draw silently
   corrupts the others.
3. **It omits the affected index count.** Shortening a request changes the draw range. Report the original request, available capacity, triangles retained and any missing data.

Use step 5 of §13.1 to adjust the specific draw declaration in a working copy. Verify `0 < count <= total - first` and `count % 3 == 0`.

```bash
# Compute the safe value first, then decide whether to accept it.
# Output goes to stdout; nothing is written.
python scripts/bem_repair.py ib-clamp source/Meshes/Component0_IB.buf \
    --first 0 --count 54018 --stride 2
# Without --accept-truncation it refuses with IB_TRUNCATION_NOT_ACCEPTED
```

When the count needs no correction, `ib-clamp` returns `changed=false`. An interval that cannot end on complete triangles yields `IB_NOT_FIXABLE`. For a correctable overrun, verify the four criteria in §3.1 and confirm the loss is acceptable before passing `--accept-truncation`. The tool returns a count for the working script to apply to the identified draw.

### 13.3 Pattern 2. Find and verify missing DDS files

When `bem_triage.py` reports a missing DDS, **"a file with the same name exists" does not mean "this
is the same texture"**. Same-name-different-content DDS files are common in real packages (one
character's skins sharing a filename, an author reusing an older asset). Blind copying puts the wrong
normal map on a face and the validator will not complain — it only checks that the bytes are legal.

Two steps, with a judgement in between:

```bash
# Use the missing file's path relative to the source package
python scripts/bem_repair.py donor-find "Textures/Body_Diffuse.dds" --root peers
```

`donor-find` **copies nothing**.

```bash
# Replace the sample path and byte count with the verified values
python scripts/bem_repair.py donor-copy "peers/outfit/Textures/Body_Diffuse.dds" -o work/textures --expect-size 1048724
```

`donor-find` returns `candidates`, `distinct_sizes` and `conflict`. A `tier=path` result matches the relative path suffix. A `tier=name` result matches the filename alone. Include subdirectories in the search for better discrimination.

| Evidence | What it establishes | Next step |
| --- | --- | --- |
| Identical `hash=` in two source packages | A possible common native trigger | Compare author, outfit, texture purpose and actual content |
| Matching relative path, filename or size | A candidate to examine | Check original records and consuming properties. Investigate size conflicts |
| Byte-identical candidate and known original | Matching file content | Check permitted use and the exact slot, then record provenance |

Copying requires `--expect-size` or an existing `--expect-sha256` value. Missing evidence yields `DONOR_NO_EVIDENCE`. This checks the selected file. The command refuses to overwrite the input path (`DONOR_WOULD_OVERWRITE`). An identical destination returns `copied=false`. A conflicting destination yields `DONOR_TARGET_EXISTS`. Use `--force` only when replacing the working copy is explicitly intended. If no candidate fits, record the missing file under §3.4. Describe a fallback to the game's texture accurately.

### 13.4 Pattern 3. Inspect large textures and preserve full resolution

**Keep mip 0 and all available mip levels by default.** The 256 MiB figure is the default comparison value in `dds-audit` and the per-texture authoring budget from BEM 1.2. Installation and rendering also depend on selected data, device capabilities, graphics backend and memory. Identify the stage that failed and check format, dimensions and bytes per level before deciding what to change. A 16K label alone warrants no mip removal.

```bash
python scripts/bem_repair.py dds-audit source/Body.dds
```

If the original exceeds the export budget, check compression format, unintended slices and target version. Preserve the original and record the gap. Consider the following command only for a separate copy where reduced quality is explicitly permitted. Skip it when full quality is required.

```bash
python scripts/bem_repair.py dds-mipdrop source/Body.dds -o work/Body-reduced.dds
```

**Why you must not copy the old ~20-line `drop_mip0_dds()`**: it hardcodes
`mip0_bytes = blocks_w * blocks_h * 16`, but bytes per block vary with the format — 8 for BC1/BC4,
16 for BC5/BC6H/BC7, and uncompressed formats have no blocks at all. It also handles only one slice:
for `array_size > 1` or a cubemap (`misc & 0x4`) there is a mip 0 in **every** slice, so slicing only
the first leaves the file length inconsistent and the runtime either rejects it or reads misaligned
data.

`dds-mipdrop` gets these right: it looks up bytes per block from the DXGI format, rebuilds slice by
slice according to `array_size`, refuses volume textures (`DDS_VOLUME_UNSUPPORTED`), asserts the
rebuilt length equals `header_len + (per_slice - mip_sizes[0]) * array_size`
(`DDS_REBUILD_MISMATCH`), refuses single-mip input (`DDS_SINGLE_MIP`), and refuses when the result is
still over the limit (`DDS_STILL_OVER_LIMIT`, unless `--allow-still-over` is explicit).

Dropping mip 0 is **lossy**: the texture blurs at close range. State that in the delivery notes; it is
not a lossless repair.

### 13.5 Pattern 4. Turn appearance states into option groups

Place `option_groups` and `component_rules` inside `manifest` in `project.json`. When moving from fixed appearances to composable options, remove `appearances` and `default_appearance_id`, replace `fixed-appearances` with `composable-options` and give each draw its own `indices` reference for 1.1 or later. This is a manifest fragment.

1. Supply one `component_rules` entry per component in target order. Each rule takes the form `{"target": N, "candidates": [...]}`. Match the length of `target.components`.
2. `when` accepts structured conditions such as `true`, `{"eq": [group, choice]}`, `{"all": [...]}`, `{"any": [...]}` and `{"not": ...}`. A string expression triggers `Invalid condition node`.

```json
{
  "option_groups": [
    {
      "id": "glasses",
      "name": "Glasses Toggle",
      "default": "on",
      "choices": [
        {"id": "on", "name": "Equipped"},
        {"id": "off", "name": "Removed"}
      ]
    }
  ],
  "component_rules": [
    {"target": 0, "candidates": [{"when": true, "operation": "keep"}]},
    {"target": 1, "candidates": [{"when": true, "operation": "keep"}]},
    {"target": 2, "candidates": [{"when": true, "operation": "keep"}]},
    {
      "target": 3,
      "candidates": [
        {"when": {"eq": ["glasses", "off"]}, "operation": "hide"},
        {"when": {"eq": ["glasses", "on"]}, "operation": "replace", "mesh": 0}
      ]
    }
  ]
}
```

Note the `keep` stubs for targets 0–2: every component needs at least one candidate, and exactly one
candidate must hold in every legal combination (`BEM_FORMAT_SPEC` §7). Do not omit untouched
components.

Run `python scripts/bem_repair.py option-audit work/project.json` to check rule coverage and worst-case draw counts. Read `truncated` as well. Count draws per mesh as described in §13.15.

### 13.6 Pattern 5. Materials, motion and skeleton placement

[Audit the actual project](BEM_PROJECT.md) and identify the active look, donor, receiver and material slot. Verify the property against the target shader. Save this illustrative fragment as `surface.json`.

```json
{"material_overrides": {"floats": {"_Smoothness": 0.3}}}
```

```sh
python scripts/bem_project.py audit model.bem --section draws
python scripts/bem_project.py apply model.bem surface.json --draw 0 2 -o surface.bem
python scripts/bem_project.py audit surface.bem --section draws --mesh 0
```

- **1.5 materials and motion.** Use [material patches](BEM_MATERIALS.md) for one draw or an exact selection. Link sliders to declared parameter IDs. Bind drivers to the actual receiver and slot. Check queues, passes, keywords and restoration after playback.
- **1.6 placement and props.** For character height, use the [target skeleton root’s local position](BEM_RIG.md). Keep the source poses intact. Check the root, driver and bind poses for each affected resource. For an isolated prop, calibrate its socket.

### 13.7 Pattern 6: Normalising duplicate entry INI sections (`ini-audit` / `ini-normalize`)

`efmi_source.sections()` reports `duplicate INI section` on repeated names. The table describes single-file normalization by `ini-normalize`. Across files, also check namespaces, includes and the actual `ignored` records from `bem_merge`.

| Section class | Examples | What a repeat actually does |
| --- | --- | --- |
| Prefix-less "global" | `Constants`, `Present`, `Rendering` | **Appends** in source order; a later assignment to the same variable wins |
| Prefixed | `TextureOverride*`, `CommandList*`, `Resource*`, `Pool*`, `Key*` | **First occurrence only**; later copies are parsed and discarded |

So "keep the first one" is wrong for a global, and "merge everything" is wrong for a prefixed section.

```bash
python scripts/bem_repair.py ini-audit source/mod.ini
python scripts/bem_repair.py ini-normalize source/mod.ini -o work/mod.norm.ini
```

`ini-normalize` proves two things before writing, and refuses if either fails:

1. **Projection unchanged**: the source and the result are each projected to `(per-section active
   statement vectors, key lookup table)` and the two must be equal — first assignment wins for
   prefixed sections, last assignment wins for globals. Otherwise `INI_PROJECTION_CHANGED` names the
   differing sections.
2. **Idempotence**: a second normalisation pass over the result must be a no-op, else
   `INI_NOT_IDEMPOTENT`.

It also refuses two shapes it will not infer: `namespace =` (an explicitly empty namespace changes
the global append rule) and an indented header (`efmi_source.sections()` requires `[` at column zero
while a human reader counts the section — the two readers disagree about what the file contains, so
the tool does not pick a side).

**Measured** (`伊冯-沁夏霓光`, three live INIs):

| File | Source | After normalisation |
| --- | --- | --- |
| `065f9a34….ini` | `efmi_source.sections()` raises `duplicate INI section: Constants` | 202 sections, passes |
| `ce1deef2….ini` | 5 sections, passes | 5 sections, passes (unchanged) |
| `f38d483e….ini` | raises `duplicate INI section: Constants` | 6 sections, passes |

In `065f9a34` both `[Constants]×3` and `[Present]×3` are append-semantics, with active statement
counts of `[27, 7, 43]` and `[1, 9, 54]` — all three copies carry content, so dropping any one of
them changes the result.

### 13.8 Pattern 7: Collapsing conditional texture overrides (`texture-normalize`)

`component_auto.texture_table` accepts exactly one shape:

```ini
[TextureOverride_X]
hash = <hex>
if $object_detected
this = ResourceY
endif
```

Sources often write `if $swapvar_body==0 / this = ResourceA / else / this = ResourceB / endif`. That
is **not a defect**, it is a state choice. `texture-normalize` resolves the branch for a stated
state, rewrites it into the accepted shape, and then re-walks its own output to prove the selected
resource did not change (`TEXTURE_SELECTION_CHANGED` if it did).

```bash
python scripts/bem_repair.py texture-normalize work/mod.norm.ini -o work/mod.tex.ini
python scripts/bem_repair.py texture-normalize in.ini -o out.ini --set '$swapvar_body=1'
```

The order in which the environment is built matters, and getting it backwards silently drops every
override: `Constants` declarations → built-in assumptions (`$object_detected=1`, `$mod_enabled=1`,
`$lod_level=0`, `$lod_detected=0`) → `--set`. `Constants` declares the **pre-detection** values
(commonly `$object_detected = 0`) while a conversion is by definition the detected, mod-enabled
state, so the assumptions must override the declarations. Measured on `伊冯-围裙`: with the order
reversed all 21 overrides were dropped; corrected, all 21 are selected.

Per-draw `ps-tN =` overrides are left alone and reported under `left_untouched` — collapsing one
would change which texture a draw binds.

Two more traps make a condition look unresolvable when the package is fine:

- **Variable name case.** 3Dmigoto variable names are case-insensitive: `$SocksColor` in `Constants`
  and `$sockscolor` in a condition are the same variable. An exact-match environment reports every
  such condition as unknown. Measured on `伊冯-沁夏霓光`: 5 texture sections refused before the fix,
  all 22 selected after it.
- **Resale watermarks.** Same rule as above — strip them with `bem_merge`'s patterns before
  structural analysis, or the banner line is read as an unsupported statement.

### 13.9 Pattern 8: Entry program lowering and template drift (`entry-normalize`)

`component_auto.validate_entry` checks the dispatcher. For `ENTRY_PROGRAM`, distinguish the four cases below.

| Symptom | Reading | Action |
| --- | --- | --- |
| Old inline `if $mod_enabled && DRAW_TYPE == 4 / handling = skip / run = CommandListX / endif` | older template | **Lowerable**: rewritten to a fixed LOD0 callback + synthesised dispatcher + `$component_count` |
| Dispatcher is **missing** template statements | package older than template | **Upgradable**: the whole body is replaced with the canonical nine lines, and the added lines are reported |
| Dispatcher has **extra** statements the template does not know | package **newer** than the converter | **Refuse** `ENTRY_TEMPLATE_STALE` with the extra list; the converter template is what needs fixing |
| Component declares `$\EFMIv1\gpu_posed = 0` | its draw stays in the original skeleton | **Refuse** `ENTRY_CPU_POSED_COMPONENT`; BEM cannot re-target it |

The third case is the most important finding of this round. `伊冯-围裙` is a package the complex set
marks as **successful**, yet 10 of its 11 entries are blocked by
`ENTRY_PROGRAM: 分发流程超出已支持的 ComponentN 模板`, and the real difference is four **added**
statements:

```
$\EFMIv1\bones_count = $bones_count
$\EFMIv1\instance_count = $max_instance_count
$\EFMIv1\custom_mesh_scale = 1.00
CommandList\EFMIv1\Callback_MergedSkeleton_ConnectComponent = ref CommandList_MergedSkeleton_ConnectComponent
```

Deleting those four to "fix" the package would also delete merged-skeleton wiring, instance counts
and custom mesh scale. The correct conclusion is that **the converter template lags the EFMIv1
runtime**, and the template is what must be extended — not the package. The eleventh entry
(`Component10`) declares `gpu_posed = 0`, a different class that also cannot be rewritten.

The opposite case is `伊冯-沁夏霓光`: all 10 entries are old inline form (`handling = skip` inside the
guard), and after lowering 10/10 pass `validate_entry`, with the dispatcher and `$component_count = 10`
filled in automatically. Four of those entries only suppressed and never drew, so an empty
`CommandListBEMReviewedHideN` callback is synthesized for each by `entry-normalize`.

Two details that are easy to get wrong:

- Resale watermarks (`【防倒卖：…】_702728`) are spliced in after `endif`. They are not statements; strip
  them with `bem_merge`'s own rule (no `=` and a bracketed CJK banner) before structural analysis, or
  2 of 10 entries are misjudged.
- Each rewritten entry is parsed and checked again with `component_auto.validate_entry`. A failed check yields `ENTRY_STILL_INVALID`. A missing module yields `ENTRY_TEMPLATE_UNAVAILABLE`.

### 13.10 Pattern 9: Skin palette and vertex compaction (`skin-audit` / `skin-fix` / `vertex-compact`)

These three only apply to an **unpacked project** (`project.json` + `payloads/`). A packed `.bem`
stores payloads compressed, so "fix one vertex" would mean rewriting the whole container.

Check the index width in §5.1 first. The authoring tool uses a 256-entry palette budget. Target a weight sum of 65535 for UNORM16 or 1.0 for float. Clear invalid placeholders in zero-weight slots. Every weighted reference must identify a valid bone.

```bash
python scripts/bem_repair.py skin-audit work/project.json
python scripts/bem_repair.py skin-fix  work/project.json -o work/fixed
python scripts/bem_repair.py vertex-compact work/project.json --mesh 0 -o work/compact
```

`skin-fix` zeroes only out-of-palette indices on **zero-weight** slots; a weighted overrun is refused
(`SKIN_BONE_OUT_OF_PALETTE`) because zeroing it drops that geometry onto the root bone. Only
`--zero-weight-policy first` touches vertices whose four weights are all zero (giving the whole weight
to bone 0), which is a visible change and therefore opt-in. When no vertex needs a change it writes
nothing and returns `written: false` — copying tens of megabytes to prove there was no work is not a
repair.

`vertex-compact` has three constraints; miss one and it produces a worse package:

1. **A shared buffer must be compacted as one group.** When several meshes read the same vertex
   buffer, compacting one leaves the old buffer in place and the package grows. Measured on
   `洁尔佩塔-侦探`: mesh 0 alone compacts to 66477/203284, apparently saving two thirds — but mesh 4
   shares the same streams, and compacting the group yields 203284/203284, i.e. not one vertex is
   spare. The tool therefore decides per group and refuses (`VERTEX_COMPACT_NOOP`) rather than hand
   back a larger package.
2. **Row-by-row verification before writing.** For every draw and every index, the bytes of the
   corresponding row in the new buffer must equal the old one. That is a far stronger proof than
   "the triangle count is unchanged" — any change in position, weight or bone is caught.
3. **Recheck payload IDs.** Compaction remaps sparse morph deltas with the vertices while preserving index width and drawn rows. `prune_payloads` tracks driver sounds, rest poses, per-component bind matrices and package assets. Check the new IDs by following references, then verify the affected meshes with `deformation-audit` and `bem_project.py audit --deep`.

### 13.11 Pattern 10: Merged-skeleton skin rewrite (`skin-convert`)

The moment an EFMI export wires `Callback_MergedSkeleton_ConnectComponent`, its skin stream carries
**global** bone ids, and a BEM mesh may only reference its own palette. Two source layouts, both of
which must be converted to a mesh-local palette:

| Source stride | Form | Contents |
| --- | --- | --- |
| 8 | rigid | 4 × UINT16 global bone ids |
| 16 | weighted | 4 × UNORM16 weights (offset 0) + 4 × UINT16 global ids (offset 8) |

`skin-convert` supports two output layouts. Stride 12 holds four UNORM16 weights and four UInt8 indices. Stride 32 holds four Float32 weights and four UInt32 indices. Choose one command below and use a fresh output directory.

```bash
python scripts/bem_repair.py skin-convert work/project.json --mesh 0 -o work/native
python scripts/bem_repair.py skin-convert work/project.json --mesh 0 --target-stride 32 -o work/native
python scripts/bem_repair.py skin-convert work/project.json --mesh 0 --palette palette.json -o work/native
```

Ordinary targets use first-use palette order. Use stride 12 for 1.0. A 1.6 skeleton needs a proven common original slot order across receivers to preserve `bone_paths` and `bind_space`. Meshes sharing a skin buffer are processed together. Verify each weighted index and bone path and inspect `unreferenced_rows_initialized`. Common refusals include `SKIN_PALETTE_OVERFLOW` (used references exceed the tool budget), `SKIN_BONE_OUT_OF_TABLE`, `SKIN_ALREADY_NATIVE`, `SKIN_NO_BONE_TABLE` and `SKIN_UNKNOWN_LAYOUT`. Check the target component's bone table when omitting `--palette`.

### 13.12 Pattern 11: Texture override classification and duplicate identities (`texture-audit`)

`component_auto.texture_table` accepts only `hash =` + `if $object_detected` + `this = Resource`.
`texture-audit` sorts every `TextureOverride*` section into four kinds and **reproduces the exact
error the automatic path would raise**:

| kind | Meaning | What the auto path concludes |
| --- | --- | --- |
| `static` | the accepted shape above | convertible |
| `per_draw` | `ps-tN = ResourceX` binds one slot for one draw | `TEXTURE_STATE: 不支持的贴图语句` |
| `empty` | hash only, no statements | `TEXTURE_STATE: 不完整的贴图覆盖` |
| `unsupported` | anything else (e.g. a `$active = 1` marker section) | `TEXTURE_STATE: 不支持的贴图语句` |

Duplicate hashes enter `blockers`. Inspect trigger conditions and consumers to identify the effective texture. Check `manual_review` items individually. Explicit `ps-tN = null` writes are listed in `cleared_slots`. `texture_slots` select conditional replacements. Omitting a replacement leaves the original binding in place. See §6.3 for explicit clearing.

Measured: `伊冯-围裙` has 11 entries, 21 static overrides, 0 duplicates. `诀-庆典` (M0488) has two
`TextureOverride.Active.Mark` sections carrying `$active = 1`; they land in `manual_review` without
blocking.

### 13.13 Pattern 12: Locating a character-catalog gap (`catalog-gap`)

`component_auto.match_catalog` requires **every** `ComponentN` identity to appear in **one and the
same** character's `catalog/*.json`. One missing hash rejects the whole package, and the error does
not say which one. `catalog-gap` answers that:

```bash
python scripts/bem_repair.py catalog-gap work/mod.ini
python scripts/bem_repair.py catalog-gap work/mod.ini --catalog-dir "../../catalog"
```

Common `verdict` values follow. Entry families that do not need the character catalog can return `not-required`.

- `matched` means one profile covers all entries. Check entry logic, buffers and materials separately.
- `ambiguous-profile`: several do — `match_catalog` rejects it as ambiguous; check for a duplicated
  profile.
- `mixed-characters`: the missing identities **belong to other characters** — the pack mixes parts
  from more than one character and no single profile can ever satisfy it. `identities_present_elsewhere`
  names the owners.
- `unknown-identity`: nobody knows them — the "native resource ↔ EFMI hash" join itself is missing.
- `partial`: both of the above.

It also recognises four entry families, which is the precondition for judging convertibility:

| Entry family | Shape | Has a reader |
| --- | --- | --- |
| `component-n` | `TextureOverride_(EntryPoint_)?ComponentN` | yes (`component_auto.BASE`) |
| `hash-lod` | `TextureOverride_(EntryPoint_)?LODn.<hash>_<count>_<first>` | yes (`efmi_lod_source.ENTRY`) |
| `bare-hash` | `TextureOverride_<hash>_<count>_<first>` | **no** |
| `ib-component` | `TextureOverride_IB_<hash>_<label>_ComponentN` | **no** (only `bem_triage` reads it as a CrossIB redirect) |

The last two are reported as `ENTRY_FAMILY` blockers: even with every identity resolved they cannot
be lowered.

**One easy mistake**: in `ib-component` the 8 hex digits in the section name are **not** the draw
identity — they are the resource-group tag the author exported the vertex/index buffers under. The
real identity is the body's `hash =`. Measured: `TextureOverride_IB_b21b22ac_衣服_Component1` has
`hash = 586b4574`, so reading the identity from the name yields a hash nobody knows and also trips a
bogus "name disagrees with body" error. The tool therefore records the name's hash separately as
`resource_tag`. Likewise the `ComponentN` in that family repeats once per part (cloth/body/skirt all
have a `Component1`), so it cannot be used for duplicate detection the way `component-n` is.

Hash-named entries (`bare-hash`) carry their own index count and never consult a catalog, so there
`catalog_required: false` and a gap is informational only.

Measured over the 15-package complex set: 3 `matched`, 10 `unknown-identity`, 2 `not-required`
(the entry family has no reader but also needs no catalog). In other words, "the catalog is missing
identities" accounts for two thirds of this corpus — it is not an occasional case.

### 13.14 Pattern 13: Body parameters and delta payloads (`deformation-audit`)

`bem_v13.validate_manifest` raises on the first violation, so one bad frame reports one problem.
`deformation-audit` walks all the rules and then **actually decodes every delta payload**:

```bash
python scripts/bem_repair.py deformation-audit work/project.json --minor 3
```

Use an editable project with `--minor` 3, 4, 5 or 6. Material-only sliders also get checks for parameter references, types, ranges and capability flags. Check 1.6 poses and bind matrices using `bem_project.py audit --deep`, then run official `validate` on the output. For morphs the audit also checks the following items.

- frame ticks aligned to `min` by `step`, strictly increasing, and **covering both** `min` and `max`;
- exactly one `{"value":neutral,"neutral":true}` neutral frame, and it carries no payload;
- a non-neutral frame's fields are exactly `value/payload/count/encoding`; `count` may be 0 but not
  exceed the vertex count;
- the payload length is **exactly** `4 + J + 16N`, `J` in 1..4096, the header JSON is
  `{"count":N,"encoding":"sparse-position-f32"}`, indices in range and unique within the frame,
  deltas finite;
- the deformed mesh must have a Float32 XYZ position attribute (semantic 0, format 0, dimension 3).

`DEFORM_PAYLOAD_SIZE` and `DEFORM_PAYLOAD_HEADER` usually appear together: a frame claiming `count=3`
while the payload holds 2 records breaks both — the typical trace of a hand-edited frame table.

### 13.15 Pattern 14: Option-space enumeration and the 256 ceiling (`option-audit`)

The authoring tools use `bem_v11.analyze_selection_space` for symbolic analysis. `option-audit` enumerates states to identify a concrete combination that breaks a rule.

```bash
python scripts/bem_repair.py option-audit work/project.json
```

- A group whose `available_when` is false **has no value** during enumeration, and any `eq` against
  it is false — so "the group is hidden" is itself a state and cannot be modelled as a plain
  Cartesian product.
- A combination is legal only when every `selection_constraints` entry holds; the default
  combination must be legal too (`OPTION_DEFAULT_ILLEGAL`).
- Every rule is evaluated per state: 0 candidates → `OPTION_RULE_UNCOVERED`, ≥2 →
  `OPTION_RULE_AMBIGUOUS`; both carry the first offending state.
- The authoring limit is 256 draws per mesh in each valid state. Check two meshes with 200 draws each separately, then check aggregate budgets for the actual selection.
- At 250000 enumerated states, read `truncated` and `note`. If truncated, report only the scope examined.

### 13.16 Pattern 15: CrossIB geometry grouping (`ib-groups`)

Source-side CrossIB auditing is impossible: once a redirect shader appears, a draw's range no longer
bounds against the buffer its `ib = ref X` names (which is why `bem_triage` skips it, see
`CROSS_IB_SECTION_SKIPPED`). After conversion the question becomes answerable again: group the meshes
by the **bytes they actually index**.

```bash
python scripts/bem_repair.py ib-groups work/project.json
```

- `shared-topology` (same index bytes, different vertices) is the normal CrossIB outcome: one
  topology, several skins.
- `exact_duplicates` names byte-identical meshes; the packer dedups payloads anyway, so this is
  informational.
- `same_count_variants` (same length, different bytes) is a topology variant, not a defect.
- `index_size_conflicts` is the only real error: one index buffer cannot be read at two widths.

### 13.17 Pattern 16: Shape keys as a slider (`shape-params`)

A source package's ShapeKey data is not "one pose" but "a whole adjustable range". The
`ShapeKeyVertexOffsets` buffer holds the **weight-1 vertex delta** and Unity blends it linearly in
the weight; the value in `[Constants]` is only the **starting point** the source author picked. So
emit two frames covering 0..1000 instead of baking the source default into the vertices and shipping
a static mesh.

```bash
python scripts/bem_repair.py shape-params "mod/yvonne" work/project.json --output work/body-morphs.json
```

The result is a `kind: bem-position-morphs` binding specification for the builder. Here is a fragment.

```json
{"schema":1,"kind":"bem-position-morphs",
 "parameters":[{"id":"shape_0_0","name":"Component 0 shape 0","min":0,"max":1000,
                "neutral":0,"default":500,"step":1}],
 "mesh_deformations":[{"mesh":0,"parameter":"shape_0_0","frames":[
    {"value":0,"neutral":true},
    {"value":1000,"efmi":{"source":"../../mod/yvonne","ini":"main.ini","component":0,
                          "shape_key":0,"vertex_order":"exported"}}]}]}
```

- Frames carry an `efmi` binding, never copied offsets: decoding happens at build time in
  `efmi_shapes.decode_binding`, so the deltas always follow the source buffer and cannot drift
  through transcription.
- `default` comes from the source constant, so the slider starts where the source sits; `neutral`
  is always 0.
- Component-to-mesh mapping goes through the **default appearance**:
  `appearance.components[].target` indexes `target.components[].id`, and `.mesh` is the target mesh
  index. Components the default appearance does not replace are skipped and listed under `skipped`.
- Refusals and blockers: `SHAPE_DATA_ABSENT` (no declarations and no setter call at all),
  `SHAPE_NOT_DRIVEN` (buffers declared and initialised but **no caller ever runs the setter**, so the
  source sliders are dead at weight 0 and there is no default to convert — M0265 is exactly this:
  `[Constants]` only runs `CommandListInitializeShapeKeys`, `$shapekey_id` / `$shapekey_value` are 0,
  and `CommandListSetShapeKey` appears only inside a comment), `SHAPE_SOURCE_ARCHIVE` (rar/7z need an
  external backend — unpack first), `SHAPE_RESOURCE_MISSING`, `SHAPE_VERTEX_MAP_REQUIRED` (source
  vertex ids past the exported mesh need an explicit `vertex_map`), `SHAPE_KEY_OUT_OF_RANGE` (key
  past `batch*127`), `SHAPE_POSITION_ATTRIBUTE` (no Float32 XYZ position attribute),
  `SHAPE_NO_DRIVEN_KEY` (every weight for that component is zero).
- `shape-params` derives the mapping from a fixed default appearance. For composable projects, verify the mesh chosen by each option. Provide `vertex_map` when vertices have been duplicated or reordered. Indices being in range alone cannot prove identical order.
- Resolve `efmi` bindings with `pack --deformations`, then `unpack` into a project with actual deltas and run `deformation-audit`. Auditing the binding file alone cannot verify the binary deltas.

### 13.18 Retest and verify

Run these commands from the repository root. The first applies shape bindings to an existing editable project. If the script in §13.1 already produced the package, start with `validate` on that output.

```bash
python tools/CustomModel/bem_tool.py pack work/project.json --deformations work/body-morphs.json -o work/model.bem
python tools/CustomModel/bem_tool.py validate work/model.bem --report work/validate.json
python tools/CustomModel/bem_tool.py unpack work/model.bem -o work/readback
python tools/CustomModel/skills/bem-creator/scripts/bem_repair.py deformation-audit work/readback/project.json
```

1. Unpack to a fresh output directory each time. Check `success`, `issues`, format version and package ID. Read `issues[].message` for a failure, correct the working copy and rerun the same check.
2. Check explicit 1.4 resources per platform as described in §9.1. Record author validation, runtime import and in-game rendering separately. Investigate the native source and data of any component flagged at import.
3. Compare the final file with the reported options, materials and morph ranges. Keep a list of outstanding in-game checks.

### 13.19 Delivery notes for users

Replace the bracketed text below with specific results. List only the checks, repairs and exclusions that actually apply.

```markdown
### Conversion result

- **File** — `output/model.bem`, package version [version], format [BEM version].
- **Available looks** — [default outfit]. Switch [part] in [option group] in the model manager.
- **Adjustments** — [component, grounds and visual effect, such as a corrected draw count with the original IB preserved].
- **Omissions or approximations** — [external menu, material effects or other differences].
- **Verified** — [specific checks and platforms].
- **Still to check** — [scenes, team selection, motion, texture details or platforms].
```

---

## Appendix A: source-side framework reference

What a source INI calls is not always defined inside the source package. Four origins must be
distinguished; the handling differs completely:

| Origin | Signature | How to read | Conclusion |
| --- | --- | --- | --- |
| **Inside the source package** | `[CommandList...]` defined in this package | Read as an ordinary command list | Readable to the end; `bem_merge.py` locates active sections. Check the actual calls and conditions |
| **Loader's own library** | `CommandList\EFMIv1\*`, `Resource\EFMIv1\*` | Read the originals in `references/efmi/core/` | Definite semantics; static evaluation per the definition |
| **Third-party framework, published** | undefined in the package, but the framework has its own release page | Read via the interface facts in A.3; the framework itself is **not bundled** | Slots and delegated draws expand; material semantics still per package |
| **Obtainable nowhere** | undefined in the package and no findable source | Unknowable | Per-draw values unreadable; must be disclosed |

`references/efmi/` holds an **unmodified copy** of the library shipped with the EFMI loader
(`namespace = EFMIv1`) plus the official templates, for offline checking of "what does this statement
actually do". It is reference material: it is not built, and it is never loaded.

### A.1 What has definite semantics here

| Question | File |
| --- | --- |
| How texture overriding is triggered | `core/API.ini` (`OverrideTextures` and the per-resource identity checks) |
| How instances are identified and configured individually | `core/SpatialIdentification.ini`, `shaders/MergedSkeleton_InstanceConfigOverrider_*` |
| How bone instances are merged and offset | `core/MergedSkeleton.ini`, `shaders/MergedSkeleton_BoneData*` |
| How a shape key value becomes a vertex displacement | `core/ShapeKeys.ini`, `shaders/ShapeKeyDequantizer.hlsl` |
| What a standard source INI looks like | `mod.ini.j2`, `per_component.ini.j2` |

**How to read it**: section name first, then which slot or buffer each command writes, then follow the
`run` chain to the draw it lands on. Never assume "the name sounds like it does this" —
`OverrideTextures` sounds like it builds materials, but it only triggers a series of checks by resource
identity and defines no material itself.

### A.2 Three source behaviours that cannot be read statically

None of the three has any BEM expression, and **no amount of source completeness makes them automatic**:

1. **Per-instance decomposition** — one mesh processed instance by instance, each instance with its own
   configuration. A BEM draw is one index stream; there is no "per instance" layer.
2. **Per-instance spatial identity** — the source distinguishes "player character" from "passer-by" by the
   instance's position in space and only alters those judged to be the player. BEM has no runtime
   judgement and no input for "is this instance the player".
3. **Runtime-probed instance configuration buffer** — the slot number is found by trial, not fixed.

On encountering these, record and stop (see §12), do not "find a way to simulate". A hard-simulated
result is wrong in other contexts, and wrong quietly.

### A.3 Third-party frameworks: RabbitFX as the worked example

`RabbitFX` is a third-party framework by caverabbit, published per loader. Endfield uses the EFMI edition. The recorded release page is `https://gamebanana.com/mods/651557`. Source packages usually contain calls to a shared framework installed in the game's mod directory.

The original record describes a roughly 47 KB distribution with `RabbitFX.ini`, four HLSL files and `deltaTime.ini`, marked CC BY-NC-ND 4.0. These tools provide interface notes only. Check the files and license for the edition in use and record its version. The following slots and identifiers refer to the recorded edition.

**① The slot name is the property declaration, not a convention.** The framework's first line is
`namespace = RabbitFX`, so the empty placeholder sections `[ResourceDiffuse]`, `[ResourceGlowMap]` are
stored by the engine under `Resource\RabbitFX\Diffuse`, `Resource\RabbitFX\GlowMap`. The caller writes:

```
Resource\RabbitFX\Diffuse = ref Resource_Texture16
```

which fills that placeholder. **To decide "what is this image", read the slot name** — no guessing:

| Slot | Meaning | Register | Bound in |
| --- | --- | --- | --- |
| `Diffuse` | base colour | `ps-t70` | `CommandList\RabbitFX\SetTextures` |
| `Lightmap` | light map | `ps-t71` | same |
| `Normalmap` | normal map | `ps-t72` | same |
| `DiscardMap` | discard mask | `ps-t73` | same |
| `Rainmap` | rain mask | `ps-t74` | same |
| `GlowMap` | emission | `ps-t60` | `CommandList\RabbitFX\Run` |
| `FXMap` | effect mask | `ps-t61` | same |

Both groups are guarded by `ps == $RabbitFXMain || ps == $RabbitFXShadow` and `DRAW_TYPE == 4`.
`$RabbitFXMain = 1718.1`, `$RabbitFXShadow = 1718.2`, `$RabbitFXShadowFace = 1718.3`: **the pixel shader
version number is the channel switch**.

**② A delegated draw has its parameters in the source and its action in the framework; only both halves
together are the draw.**

```
source:      $\RabbitFX\MeshStartIndex = 9762
             $\RabbitFX\MeshDrawAmount = 8256
             run = CommandList\RabbitFX\DrawMesh
framework:   if $MeshStartIndex >= 0 && $MeshDrawAmount > 0
                 if vs == 1718.1
                     drawindexedinstanced = $MeshDrawAmount, INSTANCE_COUNT, $MeshStartIndex, 0, FIRST_INSTANCE
```

So `first = MeshStartIndex` and `count = MeshDrawAmount`; `vs == 1718.1` is the body pass, `1718.2` the
shadow pass (`DrawShadow`). The two sides spell it differently because the framework's own `namespace`
supplies the prefix — the source writes `$\RabbitFX\MeshStartIndex`, the framework writes
`$MeshStartIndex`, and it is one variable (variables follow the same rule as section names).
The framework resets both parameters to `-1` afterwards, **so one assignment covers only the single draw
that follows it**. Declaring "the draw is unknowable" on seeing `DrawMesh` is wrong: it expands, you just
have to read both sides. What is genuinely unknowable is a call whose framework cannot be obtained at all.

**③ The skeleton buffer is borrowed and returned, not a new skeleton.** The caller hands a buffer over
with `Resource\RabbitFX\T0 = ref ResourceT0`, the framework writes bones into it, and the caller takes it
back with `ResourceT0 = copy Resource\RabbitFX\T0`; `$componentOffset`, `$boneOffset`, `$totalBones` are
layout parameters the caller supplies. Conversion only needs the final buffer contents — reproducing the
framework's actions would hardcode guessed layout values.

**④ It fights `ShaderOverride` / `ShaderRegex`.** The framework's bulk is 17 `ShaderRegex` groups that
replace the game's shadow and emission shaders outright. When another installed package overrides the
same pass, they contend for the same shader and the package using the skeleton system turns entirely
invisible. That is a conflict in the machine's installed set, and the only conversion conclusion is: this
package cannot be handled automatically, record it per §12.

**⑤ Inspect actual parameters.** The recorded `Run` uses `$h/$s/$v/$brightness/$interpolate` and constant groups 217 and 172. Identify the color, brightness, interpolation and switch inputs, then check the target shader before using static overrides, parameter bindings or a clock driver. Document any behavior that lacks an equivalent.

**⑥ Matching one spelling misses the rest.** The corpus writes the same namespace as both `RabbitFX` and
`RabbitFx`, and `Commandlist` also appears lower-cased. Match case-insensitively.

**How to use these facts**: is this image the base colour → the slot name (①); what index range does a
draw cover → combine the source parameters with the formula in ②; is this section a skeleton extension →
look for the `T0`/`CB1` round trip and a `componentOffset` assignment (③). None of the three requires the
framework itself.

---

## Appendix B: one-page flow card

```
-1 resolve effective sections (prerequisite for everything below)
   python scripts/bem_merge.py source
   inspect duplicates, includes, namespaces and ignored sections per §13.7
   list discarded sections and why; skipping this duplicates counts everywhere downstream
⓪ mechanical triage (5 minutes, saves hours)
   python scripts/bem_triage.py source
   classify missing assets as draw inputs, framework inputs to review, or unused residue
   index overrun: report first+count vs capacity; skip CrossIB sections
   entry family: ComponentN / HASH_N_N / LODN.HASH_N_N; TextureN is not an entry
① read the entry
   outer directory → entry INI → reachable state list (including persistent key initial values)
   python scripts/bem_state_probe.py source  what each state draws, which texture it uses
   framework-delegated draws (DrawMesh and friends): add source parameters to framework actions (A.3)
② establish identity
   catalog/alias library → byte comparison → geometry comparison → descriptor recompute → cross-package reuse
   python scripts/bem_peer.py --root peers --target source   verify candidate and consumer
   record L1/L2/L3 for each; L4 is not used
③ verify integrity
   IB/VB four criteria → repairable / unrepairable
   source's own errors (typos / segment counts / undeclared) recognised separately
④ align structure
   one-to-one / one-to-many (classify by triangle) / many-to-one (twin submeshes)
   split merged meshes + verify weights block by block
⑤ map skeleton
   index width and active palette → group offsets → bone names → weighted references
   generational shifts handled separately (top-down remap)
⑥ route materials
   check the target material's own table first → cost of a whole-material donor → bind per draw
   keep components: check consumers → suppress slot residue → infer ps-t per package
⑦ install states
   count reachable states correctly → fold where folding has comparison evidence → conditional draws
⑧ draw the exclusion line
   walk the decision tree; judge animation by "worth it", not "possible"
⑨ write the package + validate + disclose
   stage → validate structure and geometry → compare a same-version rewrite → atomic replace
   log offline checks per platform, evidence for each property and untested scenes
   re-read the package at registration and recompute appearances; do not trust the report
   bem_audit.py  periodically cross-check ledger / report / artifact
```

**One last sentence**: no rule in this document replaces "go and find the consumer". Every decision
returns to the same question — **which draw, which material slot, which bone actually uses this data**.
Answer it and the work is doable; fail to answer it and record a failure, rather than fudging with similarity.

---

## Appendix C: toolchain

Paths start at `skills/bem-creator/`. Inspect the source directory read-only first. For commands that write files, choose a workspace or candidate output. Check each tool's arguments with `--help`.

```bash
python scripts/bem_merge.py source --show-ignored --show-includes
python scripts/bem_triage.py source --json
python scripts/bem_state_probe.py source --limit 512 --json
python scripts/bem_peer.py --root peers --target source --json
python scripts/bem_audit.py --package work/model.bem --json
```

| Script | Purpose | Results and scope |
| --- | --- | --- |
| `bem_merge.py` | Resolve active INI sections | Expands includes, resolves namespaces and lists ignored sections. `--emit` writes the result |
| `bem_triage.py` | Inspect the input | Entry families, missing resources, framework references and suspected overruns. Save a report with `--output` |
| `bem_state_probe.py` | Check states | Review key values, textures and draws by state. The default budget is 512 states |
| `bem_peer.py` | Search sibling packages | `--root` sets the search area. `--target` derives missing assets and `--need` names an item explicitly. Verify candidates under §13.3 |
| `bem_ini.py` | Helper for the other scripts | Parses INIs and evaluates conditions. Undefined identifiers return `None` |
| `bem_repair.py` | Audit and repair working copies | See §13 for individual commands. Check supported layouts and versions before writing |
| `bem_assemble.py`, `bem_compose.py` | Assemble or combine models | A CLI supports recipes and default conversion. State assembly needs source modules. Composition uses the native composer |
| `bem_project.py`, `bem_rig.py` | Audit and edit one work | [Project commands](BEM_PROJECT.md), [materials](BEM_MATERIALS.md) and [skeletons](BEM_RIG.md) |
| `bem_audit.py` | Recheck a delivery | Use `--package` for one file. Use `--tasks` and `--reports` to compare batch records |

**Before delivery**

- [ ] Trace every replacement draw to the original resource, bones, material slots and source files.
- [ ] Check each Windows and Android target, baseline, LOD, texture dimensions and mip levels. Keep unapproved substitutions and quality reductions out of the final package.
- [ ] Retest defaults, switching conditions and slider endpoints. Record incomplete enumeration and unsupported behavior.
- [ ] Reopen the final package with the main tool. Report author validation, import results and in-game checks separately. Deliver the package, report and outstanding checks.

**End of document**
