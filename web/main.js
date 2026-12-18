const containerList = document.getElementById("main");
const loadStatus = document.getElementById("load-status");
const detailsPanel = document.getElementById("container-details");

let containers = [];
let selectedContainer = null;
let selectedErrors = [];
let selectedErrorIndex = 0;
const AI_ASSESSMENT_STORAGE_PREFIX = "logwatch-ai-assessment:";

function error_context_signature(errors) {
    return JSON.stringify(errors || {});
}

function store_ai_assessment(containerId, errors, assessment) {
    if (containerId === undefined || containerId === null) {
        return;
    }
    const key = `${AI_ASSESSMENT_STORAGE_PREFIX}${containerId}`;
    try {
        if (!assessment) {
            sessionStorage.removeItem(key);
            return;
        }
        sessionStorage.setItem(key, JSON.stringify({
            errorContext: error_context_signature(errors),
            assessment
        }));
    } catch (error) {
        // Assessment display still works for the current page if browser storage is unavailable.
    }
}

function restore_cached_assessment(container) {
    if (container.id === undefined || container.id === null) {
        return;
    }
    const key = `${AI_ASSESSMENT_STORAGE_PREFIX}${container.id}`;
    try {
        const saved = sessionStorage.getItem(key);
        if (!saved) {
            return;
        }
        const cached = JSON.parse(saved);
        if (cached.errorContext === error_context_signature(container.errors) && cached.assessment) {
            container.assessment = cached.assessment;
        } else {
            sessionStorage.removeItem(key);
        }
    } catch (error) {
        try {
            sessionStorage.removeItem(key);
        } catch (storageError) {
        }
    }
}

function get_visible_containers(allContainers, showExited) {
    return allContainers.filter((container) =>
        showExited || String(container.status || "").toLowerCase() !== "exited"
    );
}

async function load_all_server(){
    loadStatus.textContent = "Loading...";
    try {
        const response = await fetch("/load_all_servers");
        if (!response.ok) {
            throw new Error(`Request failed (${response.status})`);
        }
        const data = await response.json();
        if (!data || !Array.isArray(data.data)) {
            throw new Error("The server returned an invalid container list");
        }

        const showExited = document.getElementById("show-exited-containers").checked;
        containers = get_visible_containers(data.data, showExited);
        containers.forEach(restore_cached_assessment);
        containerList.replaceChildren();
        if (containers.length === 0) {
            const message = document.createElement("p");
            message.className = "state-message";
            message.textContent = data.data.length > 0 ?
                "No containers to show. Enable “Show exited containers” to include stopped containers." :
                "No Docker containers found.";
            containerList.appendChild(message);
        }

        for (const container of containers) {
            //takes the dicts in the list and formates them into html div elements in id = main
            //also every entrie needs a button to call /server_status/basic/reqeust_type_1 to call if
            //a seerver needs checkup
            const problemCount = get_problem_count(container);
            const normalizedStatus = String(container.status || "unknown").toLowerCase().replace(/[^a-z0-9_-]/g, "-");
            const card = document.createElement("article");
            card.className = `container-card status-${normalizedStatus}${problemCount > 0 ? " has-problems" : ""}`;

            const cardHeader = document.createElement("header");
            cardHeader.className = "container-card-header";

            const title = document.createElement("button");
            title.className = "container-title";
            title.type = "button";
            title.textContent = container.name || `Container ${container.id}`;
            title.setAttribute("title", title.textContent);
            title.addEventListener("click", () => show_container_details(container));

            const status = document.createElement("span");
            status.className = "container-status";
            status.textContent = container.status || "unknown";
            cardHeader.append(title, status);

            const meta = document.createElement("dl");
            meta.className = "container-meta";
            for (const [label, value] of [
                ["Last updated", format_date(container.last_updated)],
                ["Type", container.type || "unknown"],
                ["Version", container.version || "unknown"]
            ]) {
                const term = document.createElement("dt");
                term.textContent = label;
                const description = document.createElement("dd");
                description.textContent = value;
                meta.append(term, description);
            }

            const importanceLabel = document.createElement("dt");
            importanceLabel.textContent = "Importance";
            const importanceValue = document.createElement("dd");
            const importanceSelect = document.createElement("select");
            importanceSelect.className = "importance-select";
            importanceSelect.setAttribute("aria-label", `Importance for ${container.name || `Container ${container.id}`}`);
            for (let importance = 0; importance <= 5; importance += 1) {
                const option = document.createElement("option");
                option.value = String(importance);
                option.textContent = String(importance);
                importanceSelect.appendChild(option);
            }
            importanceSelect.value = String(Number.isInteger(container.importance) && container.importance >= 0 && container.importance <= 5 ?
                container.importance : 0);
            importanceSelect.addEventListener("change", () => update_container_importance(container, importanceSelect));
            importanceValue.appendChild(importanceSelect);
            meta.append(importanceLabel, importanceValue);

            const count = document.createElement("p");
            count.className = `problem-count${problemCount > 0 ? " has-problems" : ""}`;
            count.textContent = `${problemCount} ${problemCount === 1 ? "problem" : "problems"}`;

            const actions = document.createElement("div");
            actions.className = "container-actions";
            const checkButton = document.createElement("button");
            checkButton.type = "button";
            checkButton.className = "check-container";
            checkButton.textContent = "Check logs";
            const checkStatus = document.createElement("span");
            checkStatus.className = "check-status";
            checkStatus.setAttribute("role", "status");
            checkStatus.setAttribute("aria-live", "polite");
            checkButton.addEventListener("click", () => check_container(container, checkButton, checkStatus));
            actions.append(checkButton, checkStatus);

            const footer = document.createElement("footer");
            footer.className = "container-card-footer";
            footer.append(count, actions);

            card.append(cardHeader, meta, footer);
            containerList.appendChild(card);
        }

        const hiddenExitedCount = data.data.length - containers.length;
        loadStatus.textContent = `${containers.length} containers loaded` +
            (hiddenExitedCount > 0 ? ` (${hiddenExitedCount} exited hidden)` : "");
    } catch (error) {
        containerList.replaceChildren();
        const message = document.createElement("p");
        message.className = "state-message error";
        message.textContent = `Could not load containers: ${error.message}`;
        containerList.appendChild(message);
        loadStatus.textContent = "Load failed";
    }
}

function get_problem_count(container) {
    if (typeof container.problems === "number" && Number.isFinite(container.problems)) {
        return container.problems;
    }
    if (typeof container.error_count === "number" && Number.isFinite(container.error_count)) {
        return container.error_count;
    }
    if (Array.isArray(container.errors)) {
        return container.errors.length;
    }
    if (container.errors && typeof container.errors === "object") {
        return Object.keys(container.errors).length;
    }
    return 0;
}

function format_date(value) {
    if (!value) {
        return "Unknown";
    }
    const date = new Date(value);
    return Number.isNaN(date.getTime()) ? String(value) : date.toLocaleString();
}

async function update_container_importance(container, select) {
    const previousImportance = String(Number.isInteger(container.importance) ? container.importance : 0);
    const importance = Number(select.value);
    select.disabled = true;
    try {
        const response = await fetch(`/containers/${encodeURIComponent(container.id)}/importance`, {
            method: "PUT",
            headers: {"Content-Type": "application/json"},
            body: JSON.stringify({importance})
        });
        const result = await response.json();
        if (!response.ok) {
            throw new Error(typeof result.detail === "string" ? result.detail : `Request failed (${response.status})`);
        }
        container.importance = result.importance;
        await load_all_server();
        loadStatus.textContent = `Importance for ${container.name || `Container ${container.id}`} set to ${result.importance}.`;
    } catch (error) {
        select.value = previousImportance;
        loadStatus.textContent = `Could not update importance: ${error.message}`;
    } finally {
        select.disabled = false;
    }
}

function show_container_details(container) {
    selectedContainer = container;
    selectedErrorIndex = 0;
    if (Array.isArray(container.errors)) {
        selectedErrors = container.errors.map((error, index) => [index + 1, error]);
    } else if (container.errors && typeof container.errors === "object") {
        selectedErrors = Object.entries(container.errors);
    } else if (container.errors) {
        selectedErrors = [[1, container.errors]];
    } else {
        selectedErrors = [];
    }

    document.getElementById("detail-title").textContent = container.name || `Container ${container.id}`;
    document.getElementById("container-action-status").textContent = "";
    render_selected_error();
    detailsPanel.hidden = false;
}

function render_selected_error() {
    const message = document.getElementById("error-message");
    const counter = document.getElementById("error-counter");
    const assessmentRating = document.getElementById("assessment-rating");
    const previous = document.getElementById("previous-error");
    const next = document.getElementById("next-error");

    if (selectedErrors.length === 0) {
        message.textContent = "No errors recorded.";
        counter.textContent = "0/0";
    } else {
        const [number, error] = selectedErrors[selectedErrorIndex];
        const errorText = typeof error === "string" ? error : JSON.stringify(error);
        message.textContent = `Error ${number}: ${errorText}`;
        counter.textContent = `${selectedErrorIndex + 1}/${selectedErrors.length}`;
    }

    previous.disabled = selectedErrorIndex === 0;
    next.disabled = selectedErrors.length === 0 || selectedErrorIndex === selectedErrors.length - 1;
    const assessment = selectedContainer.assessment;
    assessmentRating.textContent = assessment ?
        `Severity: ${assessment.severity_score}/10 — ${assessment.severity_label} (confidence ${Math.round(assessment.confidence * 100)}%)` :
        (selectedErrors.length === 0 ?
            (selectedContainer.lastCheckNoMatches ? "No AI assessment was requested." : "No AI assessment has been requested yet.") :
            "No AI assessment is saved for these errors. Select ‘Check logs’ to request one.");
    const assessmentDetails = assessment ? [
        assessment.summary,
        assessment.root_causes.length ? `Possible causes:\n- ${assessment.root_causes.join("\n- ")}` : "",
        assessment.recommended_actions.length ? `Recommended actions:\n- ${assessment.recommended_actions.join("\n- ")}` : ""
    ].filter(Boolean).join("\n\n") : "";
    document.getElementById("solution-text").textContent = assessmentDetails ||
        selectedContainer.solution || selectedContainer.ai_answer ||
        (selectedErrors.length === 0 && selectedContainer.lastCheckNoMatches ?
            "The log checker found no matching error keywords, so AI was not called." :
            (selectedErrors.length === 0 ?
                "Select ‘Check logs’ to scan this container." :
                "If the analysis request fails, check the status beside the button and the server logs. Gemini requires GEMINI_API_KEY; Ollama requires a running service and an installed model."));
}

async function check_container(container, button, status) {
    button.disabled = true;
    status.textContent = "Checking logs; an AI request will wait its turn in the queue...";
    try {
        const response = await fetch(`/server_status/basic/request_type_1/${encodeURIComponent(container.id)}`, {
            method: "POST"
        });
        const result = await response.json();
        if (!response.ok) {
            throw new Error(typeof result.detail === "string" ? result.detail : `Request failed (${response.status})`);
        }

        container.errors = result.errors || {};
        container.assessment = result.assessment;
        store_ai_assessment(container.id, container.errors, result.assessment);
        await load_all_server();
        const refreshedContainer = containers.find((item) => String(item.id) === String(container.id)) || container;
        refreshedContainer.assessment = result.assessment;
        refreshedContainer.lastCheckNoMatches = result.return_code === 0;
        show_container_details(refreshedContainer);
        status.textContent = result.return_code === 0 ?
            "No matching error keywords found; AI was not called." : "Assessment complete.";
    } catch (error) {
        status.textContent = `Check failed: ${error.message}`;
    } finally {
        button.disabled = false;
    }
}

async function refresh_inventory() {
    const button = document.getElementById("refresh-inventory");
    button.disabled = true;
    loadStatus.textContent = "Refreshing Docker inventory...";
    try {
        const response = await fetch("/server_status/basic/request_type_2", {method: "POST"});
        const result = await response.json();
        if (!response.ok) {
            throw new Error(typeof result.detail === "string" ? result.detail : `Request failed (${response.status})`);
        }
        await load_all_server();
        loadStatus.textContent = "Docker inventory refreshed";
    } catch (error) {
        await load_all_server();
        loadStatus.textContent = `Inventory refresh failed; showing saved containers: ${error.message}`;
    } finally {
        button.disabled = false;
    }
}

async function pull_repository() {
    const button = document.getElementById("pull-repository");
    if (!window.confirm("Pull latest changes into the project? This will not restart or deploy the application.")) {
        return;
    }

    button.disabled = true;
    loadStatus.textContent = "Pulling project changes...";
    try {
        const response = await fetch("/actions/git/pull", {method: "POST"});
        const result = await response.json();
        if (!response.ok) {
            throw new Error(typeof result.detail === "string" ? result.detail : `Request failed (${response.status})`);
        }
        loadStatus.textContent = `Pull complete; the app was not restarted. ${result.message}`;
    } catch (error) {
        loadStatus.textContent = `Pull failed: ${error.message}`;
    } finally {
        button.disabled = false;
    }
}

async function restart_selected_container() {
    if (!selectedContainer) {
        return;
    }
    const container = selectedContainer;
    const button = document.getElementById("restart-container");
    const status = document.getElementById("container-action-status");
    const name = container.name || `Container ${container.id}`;
    if (!window.confirm(`Restart ${name}? This briefly interrupts the container.`)) {
        return;
    }

    button.disabled = true;
    status.textContent = `Restarting ${name}...`;
    const setCompletionStatus = (message) => {
        if (selectedContainer && String(selectedContainer.id) === String(container.id) && !detailsPanel.hidden) {
            status.textContent = message;
        } else {
            loadStatus.textContent = message;
        }
    };
    try {
        const response = await fetch(`/actions/containers/${encodeURIComponent(container.id)}/restart`, {
            method: "POST"
        });
        const result = await response.json();
        if (!response.ok) {
            throw new Error(typeof result.detail === "string" ? result.detail : `Request failed (${response.status})`);
        }

        const assessment = container.assessment;
        await load_all_server();
        const refreshedContainer = containers.find((item) => String(item.id) === String(container.id));
        const isRestartedContainerSelected = selectedContainer &&
            String(selectedContainer.id) === String(container.id) && !detailsPanel.hidden;
        if (refreshedContainer && isRestartedContainerSelected) {
            refreshedContainer.assessment = assessment;
            show_container_details(refreshedContainer);
        }
        setCompletionStatus(result.message);
    } catch (error) {
        setCompletionStatus(`Restart failed: ${error.message}`);
    } finally {
        button.disabled = false;
    }
}

document.getElementById("refresh-inventory").addEventListener("click", refresh_inventory);
document.getElementById("pull-repository").addEventListener("click", pull_repository);
document.getElementById("reload").addEventListener("click", load_all_server);
document.getElementById("restart-container").addEventListener("click", restart_selected_container);
document.getElementById("show-exited-containers").addEventListener("change", load_all_server);
document.getElementById("close-details").addEventListener("click", () => {
    detailsPanel.hidden = true;
});
document.getElementById("previous-error").addEventListener("click", () => {
    selectedErrorIndex -= 1;
    render_selected_error();
});
document.getElementById("next-error").addEventListener("click", () => {
    selectedErrorIndex += 1;
    render_selected_error();
});
refresh_inventory();
