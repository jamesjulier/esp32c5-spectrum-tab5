import "./mcui-screen.js";

class McuiDevtools extends HTMLElement {
  #dirtyToggle;
  #statsText;
  #stats = {};
  #listeners;
  #automation;

  constructor() {
    super();
    const root = this.attachShadow({ mode: "open" });
    root.innerHTML = `
      <style>
        :host { display: block; }
        section { display: flex; flex-direction: column; gap: 1rem; }
        output { font-variant-numeric: tabular-nums; }
        div { display: flex; align-items: center; flex-wrap: wrap; gap: 1rem; }
        button { font: inherit; }
      </style>
      <section aria-label="Display diagnostics">
        <output data-stats>0 fps · 0% dirty · 0 rectangles</output>
        <div>
          <label><input type="checkbox"> Show dirty regions</label>
          <button type="button">Export PNG</button>
        </div>
        <slot name="controls"></slot>
      </section>
    `;
    this.#dirtyToggle = root.querySelector("input");
    this.#statsText = root.querySelector("[data-stats]");
    this.#dirtyToggle.addEventListener("change", () => this.#toggleDirty(this.#dirtyToggle.checked));
    root.querySelector("button").addEventListener("click", () => {
      const url = this.#captureDataUrl();
      if (!url) return;
      const link = document.createElement("a");
      link.download = "mcui-screen.png";
      link.href = url;
      link.click();
    });
  }

  connectedCallback() {
    this.#dirtyToggle.checked = this.#screen()?.hasAttribute("show-dirty") ?? false;
    this.#listeners = new AbortController();
    window.addEventListener("mcui:stats", (event) => this.#updateStats(event.detail), {
      signal: this.#listeners.signal,
    });
    this.#automation = {
      getStats: () => structuredClone(this.#stats),
      send: (channel, payload) => {
        const detail = { channel, payload, delivered: false };
        window.dispatchEvent(new CustomEvent("mcui:send", { detail }));
        return detail.delivered;
      },
      toggleDirty: (enabled) => this.#toggleDirty(enabled),
      captureDataUrl: () => this.#captureDataUrl(),
    };
    window.__mcui = this.#automation;
  }

  disconnectedCallback() {
    this.#listeners.abort();
    if (window.__mcui === this.#automation) delete window.__mcui;
  }

  #screen() {
    return document.querySelector("mcui-screen");
  }

  #updateStats(stats) {
    this.#stats = stats;
    const fps = (stats.fps ?? 0).toFixed(0);
    const dirtyPercent = ((stats.dirty_pixel_ratio ?? 0) * 100).toFixed(1);
    const count = stats.dirty_rect_count ?? 0;
    this.#statsText.textContent = `${fps} fps · ${dirtyPercent}% dirty · ${count} rectangles`;
  }

  #toggleDirty(enabled) {
    this.#screen()?.toggleAttribute("show-dirty", Boolean(enabled));
    this.#dirtyToggle.checked = Boolean(enabled);
  }

  #captureDataUrl() {
    const screen = this.#screen();
    if (!screen) return "";
    const display = screen.shadowRoot.querySelector('[part="display"]');
    const canvas = document.createElement("canvas");
    canvas.width = display.width;
    canvas.height = display.height;
    const context = canvas.getContext("2d");
    if (screen.getAttribute("mask") === "circle") {
      const x = canvas.width / 2;
      const y = canvas.height / 2;
      context.ellipse(x, y, x, y, 0, 0, 2 * Math.PI);
      context.clip();
    }
    context.drawImage(display, 0, 0);
    if (screen.hasAttribute("show-dirty")) {
      context.drawImage(screen.shadowRoot.querySelector('[part="dirty-overlay"]'), 0, 0);
    }
    return canvas.toDataURL("image/png");
  }
}

customElements.define("mcui-devtools", McuiDevtools);
