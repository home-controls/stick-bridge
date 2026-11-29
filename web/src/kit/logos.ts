// The Home Controls family marks (assets/logos/), by app. Every mark follows one recipe: an accent
// tile (radius 14 on a 64 grid), one white line figure, one amber "on" detail. See README "Logos".
// Vite emits each as a file for the add-ons and inlines it for one-file pages (assetsInlineLimit).
import homeControlsMark from "./assets/logos/home-controls-mark.svg";
import homeControlsGlyph from "./assets/logos/home-controls-glyph.svg";
import statusglowMark from "./assets/logos/statusglow-mark.svg";
import statusglowGlyph from "./assets/logos/statusglow-glyph.svg";
import control4StudioMark from "./assets/logos/control4-studio-mark.svg";
import control4StudioGlyph from "./assets/logos/control4-studio-glyph.svg";
import stickBridgeMark from "./assets/logos/stick-bridge-mark.svg";
import stickBridgeGlyph from "./assets/logos/stick-bridge-glyph.svg";

export const MARKS = {
  "home-controls": { mark: homeControlsMark, glyph: homeControlsGlyph },
  statusglow: { mark: statusglowMark, glyph: statusglowGlyph },
  "control4-studio": { mark: control4StudioMark, glyph: control4StudioGlyph },
  "stick-bridge": { mark: stickBridgeMark, glyph: stickBridgeGlyph },
} as const;

export type MarkId = keyof typeof MARKS;
