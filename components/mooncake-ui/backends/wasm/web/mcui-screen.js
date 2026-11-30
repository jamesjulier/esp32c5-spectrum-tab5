class McuiScreen extends HTMLElement {
  static observedAttributes = ["width", "height", "show-dirty"];

  #display;
  #overlay;
  #pixels;
  #marks;
  #image;
  #dirtyRects = [];
  #pointerId = null;

  constructor() {
    super();
    const root = this.attachShadow({ mode: "open" });
    root.innerHTML = `
      <style>
        :host { display: inline-block; }
        div { position: relative; touch-action: none; }
        :host([mask="circle"]) div { clip-path: ellipse(50% 50%); }
        canvas { display: block; width: 100%; height: auto; image-rendering: pixelated; }
        canvas[part="dirty-overlay"] { position: absolute; inset: 0; pointer-events: none; }
        :host(:not([show-dirty])) canvas[part="dirty-overlay"] { display: none; }
      </style>
      <div>
        <canvas part="display" aria-label="Simulated display"></canvas>
        <canvas part="dirty-overlay" aria-hidden="true"></canvas>
      </div>
    `;
    this.#display = root.querySelector('[part="display"]');
    this.#overlay = root.querySelector('[part="dirty-overlay"]');
    this.#pixels = this.#display.getContext("2d");
    this.#marks = this.#overlay.getContext("2d");
    this.#resize();

    const surface = this.#display.parentElement;
    surface.addEventListener("pointerdown", (event) => {
      if (this.#pointerId !== null || event.button !== 0) return;
      this.#pointerId = event.pointerId;
      surface.setPointerCapture(event.pointerId);
      this.#emitPointer("down", event);
    });
    surface.addEventListener("pointermove", (event) => {
      if (this.#pointerId === null || this.#pointerId === event.pointerId) {
        this.#emitPointer("move", event);
      }
    });
    for (const type of ["pointerup", "pointercancel", "lostpointercapture"]) {
      surface.addEventListener(type, (event) => {
        if (this.#pointerId !== event.pointerId) return;
        this.#pointerId = null;
        this.#emitPointer("up", event);
      });
    }
  }

  attributeChangedCallback(name) {
    if (name === "show-dirty") {
      this.#drawDirtyRects();
    } else {
      this.#resize();
    }
  }

  updateFrame(rgbaUint8ClampedArray, dirtyRects = []) {
    const { width, height } = this.#display;
    if (rgbaUint8ClampedArray.length !== width * height * 4) {
      throw new RangeError("RGBA data must match the logical screen size");
    }

    const firstFrame = this.#image === undefined;
    const previous = this.#image?.data;
    if (previous?.buffer !== rgbaUint8ClampedArray.buffer ||
        previous?.byteOffset !== rgbaUint8ClampedArray.byteOffset) {
      this.#image = new ImageData(rgbaUint8ClampedArray, width, height);
    }
    if (firstFrame || dirtyRects.length === 0) {
      this.#pixels.putImageData(this.#image, 0, 0);
    } else {
      for (const rect of dirtyRects) {
        this.#pixels.putImageData(this.#image, 0, 0, rect.x, rect.y, rect.width, rect.height);
      }
    }
    this.#dirtyRects = dirtyRects;
    this.#drawDirtyRects();
  }

  #resize() {
    const width = this.#dimension("width", 300);
    const height = this.#dimension("height", 150);
    if (width === this.#display.width && height === this.#display.height &&
        width === this.#overlay.width && height === this.#overlay.height) return;
    for (const canvas of [this.#display, this.#overlay]) {
      canvas.width = width;
      canvas.height = height;
    }
    this.#image = undefined;
    this.#dirtyRects = [];
  }

  #dimension(attribute, fallback) {
    const size = Number(this.getAttribute(attribute));
    return Number.isInteger(size) && size > 0 && size <= 32767 ? size : fallback;
  }

  #drawDirtyRects() {
    const { width, height } = this.#overlay;
    this.#marks.clearRect(0, 0, width, height);
    if (!this.hasAttribute("show-dirty")) return;
    this.#marks.strokeStyle = "#ff3838";
    this.#marks.fillStyle = this.#marks.strokeStyle;
    for (const rect of this.#dirtyRects) {
      if (rect.width === 1 || rect.height === 1) {
        this.#marks.fillRect(rect.x, rect.y, rect.width, rect.height);
      } else {
        this.#marks.strokeRect(rect.x + 0.5, rect.y + 0.5, rect.width - 1, rect.height - 1);
      }
    }
  }

  #emitPointer(type, event) {
    const bounds = this.#display.getBoundingClientRect();
    if (bounds.width === 0 || bounds.height === 0) return;
    const { width, height } = this.#display;
    const x = Math.floor((event.clientX - bounds.left) * width / bounds.width);
    const y = Math.floor((event.clientY - bounds.top) * height / bounds.height);
    this.dispatchEvent(new CustomEvent("mcui-pointer", {
      bubbles: true,
      composed: true,
      detail: { type, x: Math.max(0, Math.min(x, width - 1)),
        y: Math.max(0, Math.min(y, height - 1)) },
    }));
  }
}

customElements.define("mcui-screen", McuiScreen);
