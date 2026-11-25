# rigCodeEditor TODO

## Completion (toggleable)

Own brace / word completion in this pack - not in product UI packs.

- Pref (or pack option) to turn completion on and off; one gate for the
  full Code Editor and `drawLightEdit`.
- Optional completion source from the caller (name + help). Snippet macros
  come from `rigPlotter` `snippetMacroCatalog()`; this pack does not own
  that list.
- Trigger inside `{…}` (and a manual invoke if cheap). ImGui popup list,
  filter by prefix, insert on click / Enter. TextEdit has no built-in
  autocomplete - do not grow a second editor to get one.
- Keep it Pi-cheap: no language-server stack, no fuzzy megawidget.
