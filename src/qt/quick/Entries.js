// Reads the models the controls take: a JS array or a ListModel, of strings or
// of objects with a text and, by control, a detail, count, iconName, label or
// enabled.
// Segmented and Pick read their models with it.
.pragma library

function count(model) {
    if (!model)
        return 0
    return model.length !== undefined ? model.length : model.count
}

function at(model, index) {
    if (index < 0 || index >= count(model))
        return {}
    const entry = model.get ? model.get(index) : model[index]
    return typeof entry === "string" ? { "text": entry } : entry
}

// The indexes of the entries whose text or detail holds the search, in any case
function search(model, text) {
    const needle = text.trim().toLowerCase()
    const found = []
    for (let i = 0; i < count(model); i++) {
        const entry = at(model, i)
        if ((entry.text || "").toLowerCase().indexOf(needle) >= 0
            || (entry.detail || "").toLowerCase().indexOf(needle) >= 0)
            found.push(i)
    }
    return found
}
