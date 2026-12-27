.pragma library

// The item with this objectName inside another, or null.
function find(item, name) {
    for (const c of item.children) {
        if (c.objectName === name) return c
        const r = find(c, name)
        if (r) return r
    }
    return null
}
