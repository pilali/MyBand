// SPDX-License-Identifier: AGPL-3.0-or-later
// Pont entre modgui.js (mod-ui) et MyBand : une pédale seule, sans serveur mod-ui.
//
// Hôte → page : événements "myband:port" {symbol, value}, "myband:output" {symbol, value},
//               "myband:patch" {uri, type, value}
// Page → hôte : événements "myband:change" {symbol, value}, "myband:patchSet" {uri, type, value},
//               "myband:size" {width, height}, "myband:ready" {}, "myband:log" {message}

var VERSION = 'myband'
var SAMPLERATE = 48000
var DEBUG = ''
// Ce que modgui.js attend de l'interface mod-ui quand une pédale a une instance
var desktop = {
    ParameterSet: function () {},
    openPresetSaveWindow: function () {},
    openInputBoxWindow: function () {},
    pedalboard: {
        data: function () { return function () {} },
        pedalboard: function () {},
    },
}
isSDK = true // pas de serveur mod-ui : modgui.js ne fait pas ses requêtes propres au pedalboard

function Notification(type, message) {
    myband.log('[' + type + '] ' + message)
}

// pedalboard.js fournit le glisser-déposer des pédales : inutile ici
$.fn.draggable = function () { return this }

var myband = {
    backend: function () {
        return (window.__JUCE__ && window.__JUCE__.backend) ? window.__JUCE__.backend : null
    },

    emit: function (id, data) {
        var b = myband.backend()
        if (b) b.emitEvent(id, data || {})
    },

    log: function (message) {
        myband.emit('myband:log', { message: String(message) })
    },

    initData: function (name, fallback) {
        try {
            var v = window.__JUCE__.initialisationData[name]
            if (Array.isArray(v)) v = v[0]
            return v === undefined ? fallback : v
        } catch (e) {
            return fallback
        }
    },

    stripInstance: function (port) {
        // modgui.js préfixe parfois le symbole par "instance/"
        var i = String(port).lastIndexOf('/')
        return i >= 0 ? port.substr(i + 1) : port
    },

    lastWidth: 0,
    lastHeight: 0,

    reportSize: function () {
        var el = document.getElementById('pedalboard-dashboard')
        var w = Math.ceil(el.scrollWidth), h = Math.ceil(el.scrollHeight)
        if (w > 0 && h > 0 && (w != myband.lastWidth || h != myband.lastHeight)) {
            myband.lastWidth = w
            myband.lastHeight = h
            myband.emit('myband:size', { width: w, height: h })
        }
    },

    showError: function (message) {
        $('#pedalboard-dashboard').html($('<div id="myband-error">').text(message))
        myband.reportSize()
        myband.log(message)
    },
}

// Sélecteurs des paramètres fichier (modèles, IR…), affichés sous la pédale
myband.fileRows = {
    rows: {},

    build: function (effect) {
        var container = null

        for (var i in effect.parameters) {
            var p = effect.parameters[i]

            if (!p.writable || p.type !== "http://lv2plug.in/ns/ext/atom#Path")
                continue

            if (!container)
                container = $('<div id="myband-files">').appendTo('#pedalboard-dashboard')

            var row = $('<div class="myband-file">')
            $('<span class="myband-file-label">').text(p.label || p.uri.split('#').pop()).appendTo(row)
            var select = $('<select>').appendTo(row)
            var browse = $('<button>').text('Parcourir…').appendTo(row)
            row.appendTo(container)

            var entry = { param: p, select: select, value: '' }
            myband.fileRows.rows[p.uri] = entry

            select.on('change', (function (uri) {
                return function () {
                    var v = $(this).val()
                    if (v) myband.emit('myband:patchSet', { uri: uri, type: 'p', value: v })
                }
            })(p.uri))

            browse.on('click', (function (uri) {
                return function () { myband.emit('myband:browse', { uri: uri }) }
            })(p.uri))

            myband.fileRows.reload(p.uri)
        }
    },

    reload: function (uri) {
        var entry = myband.fileRows.rows[uri]
        if (!entry) return

        $.ajax({
            url: '/files/list/' + (entry.param.fileTypes || []).join(','),
            dataType: 'json',
            cache: false,
            success: function (data) {
                var select = entry.select.empty()
                $('<option value="">').text('— Choisir un fichier —').appendTo(select)
                for (var i in data.files) {
                    var f = data.files[i]
                    $('<option>').attr('value', f.fullname).attr('title', f.fullname).text(f.basename).appendTo(select)
                }
                myband.fileRows.select(entry)
                myband.reportSize()

                // test automatique (MyBand --test-modgui) : choisit le premier fichier
                if (myband.initData('selfTest', false) && !entry.tested && data.files.length > 0) {
                    entry.tested = true
                    myband.log('autotest : ' + data.files.length + ' fichier(s), choix de ' + data.files[0].fullname)
                    myband.emit('myband:patchSet', { uri: entry.param.uri, type: 'p', value: data.files[0].fullname })
                }
            },
        })
    },

    select: function (entry) {
        var found = false
        entry.select.find('option').each(function () {
            if ($(this).attr('value') === entry.value) found = true
        })
        if (!found && entry.value) {
            var name = entry.value.split(/[\\/]/).pop()
            $('<option>').attr('value', entry.value).attr('title', entry.value).text(name).appendTo(entry.select)
        }
        entry.select.val(entry.value)
    },

    setValue: function (uri, value) {
        var entry = myband.fileRows.rows[uri]
        if (!entry) return

        var known = false
        entry.select.find('option').each(function () {
            if ($(this).attr('value') === value) known = true
        })
        entry.value = value

        // un fichier qui vient d'être copié dans le projet n'est pas encore dans la liste
        if (known) myband.fileRows.select(entry)
        else myband.fileRows.reload(uri)
    },
}

window.onerror = function (message, source, line) {
    myband.log('Erreur JS : ' + message + ' (' + source + ':' + line + ')')
}

console.log = function () {
    myband.log(Array.prototype.slice.call(arguments).join(' '))
}

$(function () {
    SAMPLERATE = myband.initData('sampleRate', 48000)

    $.ajax({
        url: '/effect/get',
        dataType: 'json',
        cache: false,
        error: function () {
            myband.showError("Impossible de lire la description du plugin.")
        },
        success: function (effect) {
            var gui = new GUI(effect, {
                change: function (port, value) {
                    myband.emit('myband:change', { symbol: myband.stripInstance(port), value: value })
                },
                patchGet: function (uri) {
                    myband.emit('myband:patchGet', { uri: uri })
                },
                patchSet: function (uri, valuetype, value) {
                    myband.emit('myband:patchSet', { uri: uri, type: valuetype, value: value })
                },
                bypassed: myband.initData('bypassed', false) ? 1 : 0,
                defaultIconTemplate: 'Template missing',
                defaultSettingsTemplate: 'Template missing',
            })

            gui.render('myband', function (icon) {
                $('#pedalboard-dashboard').append(icon)

                var b = myband.backend()
                if (b) {
                    b.addEventListener('myband:port', function (e) {
                        if (gui.controls[e.symbol])
                            gui.setPortWidgetsValue(e.symbol, e.value, null, true)
                    })
                    b.addEventListener('myband:output', function (e) {
                        gui.setOutputPortValue(e.symbol, e.value)
                    })
                    b.addEventListener('myband:patch', function (e) {
                        try {
                            if (gui.parameters[e.uri])
                                gui.setWritableParameterValue(e.uri, e.type, e.value, "from-host", true)
                            else
                                gui.triggerJS({ type: 'change', uri: e.uri, value: e.value })
                        } catch (err) {
                            myband.log('patch ' + e.uri + ' : ' + err)
                        }

                        if (e.type == 'p')
                            myband.fileRows.setValue(e.uri, e.value)
                    })
                }

                myband.fileRows.build(effect)

                // La taille finale dépend des images et des polices : on la surveille un moment.
                myband.reportSize()
                var checks = 0
                var timer = setInterval(function () {
                    myband.reportSize()
                    if (++checks >= 40) clearInterval(timer)
                }, 100)
                $(window).on('load', myband.reportSize)

                myband.emit('myband:ready', {})
            }, false)
        },
    })
})
