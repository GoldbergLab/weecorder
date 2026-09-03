Good news — there's a well-developed body of work on this exact problem, and budgies (~30 g) sit right in the middle of the size class these designs were built for (10–200 g). The bad news is that almost all the literature is on passerines, and parrots have some morphological + behavioral differences that may bite (literally) when adapting these designs. Here's what's worth reading and what to watch for.

## Most directly applicable designs (ranked by how I'd start)

**1. Jirinec et al. 2021 — adjustable Teflon-ribbon leg-loop harness ([J. Field Ornithol.](https://onlinelibrary.wiley.com/doi/abs/10.1111/jofo.12353), [PDF](https://www.vitekology.org/s/Jirinec_etal_2021_JFO.pdf))**

This is probably the best starting point for you. It's an adjustable variant of the Rappole-Tipton design that you build pre-deployment and then crimp to size on the bird in the field — which solves the "I won't know the right loop size until I try it" problem. Concrete materials they use:
- **1.9 mm flattened-width tubular Teflon ribbon** (Bally Ribbon Mills, PA) — 0.0135 g/cm. Teflon is biologically inert, environmentally stable, and tubular so no edges press into skin.
- **Single-barrel metal leader sleeve crimp** (size 4, American Fishing Wire) — 0.14 g unmodified, trimmed to ~1/4 length (~0.03 g) for a final crimp.
- Construction uses contrasting black/white sewing thread as a pulling tool to thread Teflon through tag tubes.
- Field results: 90 tags deployed across 10 species, 0 birds lost their tag, no body mass reduction at recapture (avg. 359 days later) — strong evidence the design tolerates long-term wear.

**2. Rappole & Tipton 1991 figure-8 harness — the foundational design ([Holohil writeup](https://www.holohil.com/links/harness/))**

The de facto standard for 10–200 g birds. Two loops in a figure-8, ~1 mm catheter tubing, transmitter sits over the synsacrum. Useful loop-size data points around your range:
- Kentucky Warbler (12 g): **22 mm loops**
- Wood Thrush (40 g): **29 mm loops**
- Female Great-tailed Grackle (100 g): 40 mm loops

Linear interpolation puts a 30 g budgie around **~26 mm** as a starting point — but treat that as a rough first cut, not a final number.

**3. Naef-Daenzer 2007 — allometric sizing formula ([Wiley](https://nsojournals.onlinelibrary.wiley.com/doi/10.1111/j.2007.0908-8857.03863.x))**

If you want a principled starting size from body mass alone, this paper gives an allometric function calibrated on 8–400 g birds. Lets you compute loop length without iterating on a pilot bird first.

**4. Mennill DIY guide ([UWindsor](https://web2.uwindsor.ca/courses/biology/dmennill/radiotelem.html))**

Best plain-English DIY recipe I found. Uses beading-cord elastic + 5-min epoxy + super glue, with explicit dimensions for ~12 g chickadees: relaxed 3.0 cm across the figure-8, lightly stretched ~1.5 cm per loop, max stretch 6.5 cm. Includes fitting procedure (bird upside-down in banding grip, blunt object to slide loop up the leg) and removal procedure.

**5. Williamson et al. 2021 — three-loop hummingbird backpack ([Wiley](https://nsojournals.onlinelibrary.wiley.com/doi/abs/10.1111/jav.02802))**

Three-loop variant designed for very small birds, <$0.50 per harness, designed to be one-person field-applicable. Less directly applicable size-wise but worth a look for the mounting-plate concept since hummingbirds also need very lightweight rigid attachment.

**6. Marshall Radio TrackPack ([commercial product](https://marshallradio.com/ww/product/trackpack-mounting-system/))**

If you'd rather buy than build the harness portion: 36" of Teflon tubular ribbon + a brass crimping ring, built around the figure-8 paradigm. Could be a good "buy the harness, focus your time on the device" play.

## Budgie-specific caveats — where the passerine literature won't translate cleanly

1. **Parrot leg morphology differs.** Rappole & Tipton explicitly state their method works on birds with "long, external thighs" — and explicitly note it does **not** work on ducks and doves, which lack that anatomy. Budgies have a more upright, parrot-typical posture with shorter visible femurs. Whether the standard leg-loop slides cleanly into the thigh-body junction on a budgie is something I'd verify on a cadaver or with vet input before committing to a design. There may be a reason no one in the literature is using R-T harnesses on small parrots.

2. **Parrots chew everything.** Pet-parrot harness products (Aviator, FlightSuit) are full of failures because parrots methodically destroy their own harnesses. Teflon ribbon is harder to chew than nylon elastic but a budgie beak is non-trivial. Budget for retention testing as a real risk, not a theoretical one. Stay sutures along the cable run (which you already mentioned for the Stage 2 design) might also be relevant for anchoring the harness body itself.

3. **Your design has a contact-pressure requirement that telemetry harnesses don't.** Standard harnesses sit comfortably loose so the bird can move; yours needs the bone-conduction mic pressed firmly against plucked skin. You may need to add a sternal/chest strap (closer to a true "backpack" geometry than a pure leg-loop) to get the contact force, or add a foam pad behind the mic to distribute pressure and prevent abrasion against the plucked patch. Worth mocking up before fabrication.

4. **Weight budget is tight.** The "3–5% rule" for tag mass on a 30 g budgie is **0.9–1.5 g total system**. Naef-Daenzer's tit work suggests up to 5% is tolerated. This is something to nail down with your power-characterization step — if your battery alone exceeds this, the harness design is the least of your problems and you'll need to revisit cell chemistry. Worth flagging with the IACUC vet too (it was one of your questions for her).

## Suggested next step

Read Jirinec 2021 first — it's the most pragmatic field-tested design, and the adjustable-by-crimp approach will save you a lot of iteration. Use Naef-Daenzer 2007 to compute a starting loop size. Plan to validate the parrot-anatomy fit and the contact-pressure requirement on a cadaver or unanesthetized handling session before you fit a live bird under anesthesia.

I'd hold off on building anything until you have the IACUC vet's input — she'll likely have opinions on the leg-loop vs. backpack-style geometry, and welfare-driven design constraints are easier to bake in early than to retrofit.

### Sources

- [Jirinec et al. 2021 — Adjustable leg harness for tags on small/medium birds](https://onlinelibrary.wiley.com/doi/abs/10.1111/jofo.12353) ([direct PDF](https://www.vitekology.org/s/Jirinec_etal_2021_JFO.pdf))
- [Holohil — Rappole-Tipton figure-8 harness construction guide](https://www.holohil.com/links/harness/)
- [Naef-Daenzer 2007 — Allometric function for fitting leg-loop harnesses](https://nsojournals.onlinelibrary.wiley.com/doi/10.1111/j.2007.0908-8857.03863.x)
- [Mennill — Radiotracking instructions / DIY figure-8 harness](https://web2.uwindsor.ca/courses/biology/dmennill/radiotelem.html)
- [Williamson et al. 2021 — Lightweight backpack harness for hummingbirds](https://nsojournals.onlinelibrary.wiley.com/doi/abs/10.1111/jav.02802)
- [Marshall Radio TrackPack mounting system (commercial)](https://marshallradio.com/ww/product/trackpack-mounting-system/)
- [Marshall Radio mounting methods overview](https://marshallradio.com/ww/company/mounting-methods/)
- [Coturnix japonica long-term harness comparison](https://animalbiotelemetry.biomedcentral.com/articles/10.1186/s40317-021-00257-9)
- [Jirinec PDF saved locally](file:///C:/Users/GoldbergLab/.claude/projects/C--Users-GoldbergLab-Documents-GitHub-nRF5-SDK-17-1-0-ddde560-examples-peripheral-weecorder/6c896745-8e0f-4d21-8055-ea11062e1052/tool-results/webfetch-1777907891154-bvf3vo.pdf) (cached during this session)
