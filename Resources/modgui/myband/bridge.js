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
                        if (gui.parameters[e.uri])
                            gui.setWritableParameterValue(e.uri, e.type, e.value, "from-host", true)
                        else
                            gui.setReadableParameterValue(e.uri, e.type, e.value)
                    })
                }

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
