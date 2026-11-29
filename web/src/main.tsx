import { render } from "preact";
import { App } from "./App";
import { loadAuth } from "./store";
import { APPS } from "./kit/shell";
import "./kit/tokens.css";
import "./kit/base.css";
import "./kit/zigbee.css";
import "./bridge.css";

// The favicon is the Stick Bridge mark. Vite inlines it into the bundle (assetsInlineLimit), so the page fetches
// nothing; index.html only has an empty placeholder because Vite emits an asset linked from HTML as a file.
const icon = document.querySelector<HTMLLinkElement>('link[rel="icon"]');
if (icon) {
  icon.type = "image/svg+xml";
  icon.href = APPS.bridge.logo;
}

void loadAuth();
render(<App />, document.getElementById("app")!);
