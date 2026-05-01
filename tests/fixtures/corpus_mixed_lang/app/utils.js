function fetchData(url) {
    return fetch(url).then(r => r.json());
}

function renderComponent(element, props) {
    const node = document.createElement(element);
    Object.assign(node, props);
    return node;
}

function handleEvent(target, eventName, handler) {
    target.addEventListener(eventName, handler);
}

function validateForm(form) {
    return Array.from(form.elements).every(e => e.checkValidity());
}

class Component {
    constructor(template) {
        this.template = template;
    }

    mount(container) {
        container.innerHTML = this.template;
    }
}
