const assert = require("node:assert/strict");
const fs = require("node:fs");
const path = require("node:path");
const test = require("node:test");
const vm = require("node:vm");

class FakeElement {
    constructor() {
        this.children = [];
        this.listeners = new Map();
        this.attributes = new Map();
        this.textContent = "";
        this.disabled = false;
        this.hidden = false;
    }

    addEventListener(event, callback) {
        this.listeners.set(event, callback);
    }

    append(...elements) {
        this.children.push(...elements);
    }

    appendChild(element) {
        this.children.push(element);
    }

    replaceChildren(...elements) {
        this.children = elements;
    }

    setAttribute(name, value) {
        this.attributes.set(name, value);
    }
}

function load_main_script() {
    const elements = new Map();
    const storage = new Map();
    const sessionStorage = {
        getItem: (key) => storage.get(key) ?? null,
        setItem: (key, value) => storage.set(key, value),
        removeItem: (key) => storage.delete(key)
    };
    const document = {
        getElementById: (id) => {
            if (!elements.has(id)) {
                elements.set(id, new FakeElement());
            }
            return elements.get(id);
        },
        createElement: () => new FakeElement()
    };
    const context = {document, sessionStorage};
    let source = fs.readFileSync(path.join(__dirname, "..", "main.js"), "utf8");
    source = source.replace(/\nrefresh_inventory\(\);\s*$/, "");
    source += "\nglobalThis.testHooks = {get_visible_containers, restore_cached_assessment, show_container_details, store_ai_assessment};";
    vm.runInNewContext(source, context);
    return {elements, sessionStorage, hooks: context.testHooks};
}

test("AI assessments are restored only while their error context is unchanged", () => {
    const {sessionStorage, hooks} = load_main_script();
    const errors = {"1": "ERROR database timeout"};
    const assessment = {severity_score: 8, summary: "Database unavailable"};

    hooks.store_ai_assessment(42, errors, assessment);
    const reloadedContainer = {id: 42, errors: {"1": "ERROR database timeout"}};
    hooks.restore_cached_assessment(reloadedContainer);
    assert.equal(reloadedContainer.assessment.summary, "Database unavailable");

    const changedContainer = {id: 42, errors: {"1": "ERROR connection refused"}};
    hooks.restore_cached_assessment(changedContainer);
    assert.equal(changedContainer.assessment, undefined);
    assert.equal(sessionStorage.getItem("logwatch-ai-assessment:42"), null);
});

test("container details explain how to request a missing AI assessment", () => {
    const {elements, hooks} = load_main_script();

    hooks.show_container_details({id: 7, name: "api", errors: {"1": "ERROR startup"}});

    assert.match(elements.get("assessment-rating").textContent, /Check logs \(AI if errors are detected\)/);
    assert.match(elements.get("solution-text").textContent, /GEMINI_API_KEY/);
    assert.match(elements.get("solution-text").textContent, /Ollama/);
});

test("exited containers are hidden by default but can be shown", () => {
    const {hooks} = load_main_script();
    const allContainers = [
        {id: 1, status: "running"},
        {id: 2, status: "exited"}
    ];

    assert.deepEqual(hooks.get_visible_containers(allContainers, false).map((container) => container.id), [1]);
    assert.deepEqual(hooks.get_visible_containers(allContainers, true).map((container) => container.id), [1, 2]);
});

test("empty detected-error context explains that the AI was not called", () => {
    const {elements, hooks} = load_main_script();

    hooks.show_container_details({id: 7, name: "api", errors: {}, lastCheckNoMatches: true});

    assert.match(elements.get("solution-text").textContent, /no matching error keywords/);
    assert.match(elements.get("solution-text").textContent, /AI was not called/);
});
