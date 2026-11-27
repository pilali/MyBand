#include "ModGui.h"
#include "Utf8.h"

#if JUCE_PLUGINHOST_LV2
 #include <lilv/lilv.h>
#endif

#if JUCE_WEB_BROWSER && JUCE_WEB_BROWSER_RESOURCE_PROVIDER_AVAILABLE && JUCE_PLUGINHOST_LV2 && ! JUCE_WINDOWS
 #define MYBAND_MODGUI 1
 #include <ModGuiData.h>
#else
 #define MYBAND_MODGUI 0
#endif

using namespace juce;

namespace
{
    std::function<void (const String&)>& modGuiLogger()
    {
        static std::function<void (const String&)> logger;
        return logger;
    }

    void modGuiLog (const String& message)
    {
        if (auto& logger = modGuiLogger())
            logger (message);
        else
            DBG ("modgui : " << message);
    }
}

#if JUCE_PLUGINHOST_LV2
namespace
{
    constexpr const char* lv2Core   = "http://lv2plug.in/ns/lv2core#";
    constexpr const char* modgui    = "http://moddevices.com/ns/modgui#";
    constexpr const char* modNs     = "http://moddevices.com/ns/mod#";
    constexpr const char* unitsNs   = "http://lv2plug.in/ns/extensions/units#";
    constexpr const char* rdfsNs    = "http://www.w3.org/2000/01/rdf-schema#";
    constexpr const char* rdfType   = "http://www.w3.org/1999/02/22-rdf-syntax-ns#type";
    constexpr const char* atomNs    = "http://lv2plug.in/ns/ext/atom#";
    constexpr const char* patchNs   = "http://lv2plug.in/ns/ext/patch#";
    constexpr const char* presetCls = "http://lv2plug.in/ns/ext/presets#Preset";
    constexpr const char* midiEvent = "http://lv2plug.in/ns/ext/midi#MidiEvent";

    //==============================================================================
    /** Nœud lilv possédé (libéré automatiquement). */
    struct Node
    {
        Node() = default;
        explicit Node (LilvNode* n) : node (n) {}
        Node (Node&& o) noexcept : node (std::exchange (o.node, nullptr)) {}
        Node& operator= (Node&& o) noexcept { std::swap (node, o.node); return *this; }
        ~Node() { if (node != nullptr) lilv_node_free (node); }

        LilvNode* get() const { return node; }
        explicit operator bool() const { return node != nullptr; }

        LilvNode* node = nullptr;
    };

    struct Nodes
    {
        explicit Nodes (LilvNodes* n) : nodes (n) {}
        ~Nodes() { if (nodes != nullptr) lilv_nodes_free (nodes); }
        Nodes (const Nodes&) = delete;

        const LilvNode* first() const { return nodes != nullptr ? lilv_nodes_get_first (nodes) : nullptr; }
        explicit operator bool() const { return nodes != nullptr && lilv_nodes_size (nodes) > 0; }

        template <typename Fn>
        void forEach (Fn&& fn) const
        {
            if (nodes != nullptr)
                LILV_FOREACH (nodes, it, nodes)
                    fn (lilv_nodes_get (nodes, it));
        }

        LilvNodes* nodes = nullptr;
    };

    String asString (const LilvNode* n)
    {
        return n != nullptr ? String::fromUTF8 (lilv_node_as_string (n)) : String();
    }

    float asFloat (const LilvNode* n, float fallback)
    {
        return n != nullptr && (lilv_node_is_float (n) || lilv_node_is_int (n)) ? lilv_node_as_float (n) : fallback;
    }

    File asFile (const LilvNode* n)
    {
        if (n == nullptr || ! lilv_node_is_uri (n))
            return {};

        if (char* path = lilv_file_uri_parse (lilv_node_as_uri (n), nullptr))
        {
            File f (String::fromUTF8 (path));
            lilv_free (path);
            return f;
        }

        return {};
    }

    /** Dernier segment d'une URI (après '#'), comme les propriétés de port de mod-ui. */
    String fragment (const String& uri)
    {
        return uri.fromLastOccurrenceOf ("#", false, false);
    }

    //==============================================================================
    struct PortConversion
    {
        String symbol;
        float min = 0, max = 1;   // plage vue par JUCE (lv2:minimum / lv2:maximum)
    };

    struct ParameterConversion
    {
        String uri, type;
        float min = 0, max = 1;
    };

    struct Info
    {
        String uri;
        File resourcesDirectory;
        std::map<String, File> files;   // iconTemplate, settingsTemplate, javascript, stylesheet…
        String effectJson;
        std::vector<PortConversion> controlInputs;
        std::vector<ParameterConversion> parameters;
    };

    //==============================================================================
    /** Monde lilv propre aux modgui : JUCE ne donne pas accès au sien. Chargé à la demande. */
    class Database
    {
    public:
        static Database& get()
        {
            static Database db;
            return db;
        }

        ~Database()
        {
            if (world != nullptr)
                lilv_world_free (world);
        }

        void setSearchPaths (const FileSearchPath& p)
        {
            const ScopedLock sl (lock);

            if (p.toString() == paths.toString())
                return;

            paths = p;
            cache.clear();

            if (world != nullptr)
            {
                lilv_world_free (world);
                world = nullptr;
            }
        }

        std::shared_ptr<const Info> find (const String& uri)
        {
            const ScopedLock sl (lock);

            if (auto it = cache.find (uri); it != cache.end())
                return it->second;

            auto info = build (uri);
            cache[uri] = info;
            return info;
        }

    private:
        CriticalSection lock;
        FileSearchPath paths;
        LilvWorld* world = nullptr;
        std::map<String, std::shared_ptr<const Info>> cache;

        Node uriNode (const String& uri) const   { return Node (lilv_new_uri (world, uri.toRawUTF8())); }
        Node uriNode (const char* prefix, const char* name) const { return uriNode (String (prefix) + name); }

        Node worldGet (const LilvNode* subject, const char* prefix, const char* name) const
        {
            auto predicate = uriNode (prefix, name);
            return Node (lilv_world_get (world, subject, predicate.get(), nullptr));
        }

        void ensureWorld()
        {
            if (world != nullptr)
                return;

            world = lilv_world_new();

            StringArray dirs;
            for (int i = 0; i < paths.getNumPaths(); ++i)
                dirs.add (paths[i].getFullPathName());

           #if JUCE_WINDOWS
            const auto joined = dirs.joinIntoString (";");
           #else
            const auto joined = dirs.joinIntoString (":");
           #endif

            if (auto pathNode = Node (lilv_new_string (world, joined.toRawUTF8())))
                lilv_world_set_option (world, LILV_OPTION_LV2_PATH, pathNode.get());

            lilv_world_load_all (world);
        }

        const LilvPlugin* findPlugin (const String& uri)
        {
            ensureWorld();
            auto node = uriNode (uri);
            return lilv_plugins_get_by_uri (lilv_world_get_all_plugins (world), node.get());
        }

        //==============================================================================
        std::shared_ptr<const Info> build (const String& uri)
        {
            const auto* plugin = findPlugin (uri);

            if (plugin == nullptr)
                return nullptr;

            // modgui:gui : on garde le premier dont le dossier de ressources existe
            auto guiPredicate = uriNode (modgui, "gui");
            Nodes guis (lilv_plugin_get_value (plugin, guiPredicate.get()));
            const LilvNode* gui = nullptr;
            File resources;

            guis.forEach ([&] (const LilvNode* g)
            {
                if (gui != nullptr)
                    return;

                auto dir = asFile (worldGet (g, modgui, "resourcesDirectory").get());
                if (dir.isDirectory())
                {
                    gui = g;
                    resources = dir;
                }
            });

            if (gui == nullptr)
                return nullptr;

            auto info = std::make_shared<Info>();
            info->uri = uri;
            info->resourcesDirectory = resources;

            auto effect = std::make_unique<DynamicObject>();
            effect->setProperty ("valid", true);
            effect->setProperty ("uri", uri);

            {
                Node name (lilv_plugin_get_name (plugin));
                effect->setProperty ("name", asString (name.get()));
            }

            effect->setProperty ("binary", asString (lilv_plugin_get_library_uri (plugin)));
            effect->setProperty ("brand", "");
            effect->setProperty ("label", "");
            effect->setProperty ("license", "");
            effect->setProperty ("comment", "");
            effect->setProperty ("buildEnvironment", "");
            effect->setProperty ("category", Array<var>());
            effect->setProperty ("microVersion", getPluginInt (plugin, lv2Core, "microVersion"));
            effect->setProperty ("minorVersion", getPluginInt (plugin, lv2Core, "minorVersion"));
            effect->setProperty ("release", getPluginInt (plugin, modNs, "release"));
            effect->setProperty ("builder", getPluginInt (plugin, modNs, "builder"));
            effect->setProperty ("licensed", 0);
            effect->setProperty ("iotype", 0);
            effect->setProperty ("hasExternalUI", false);
            effect->setProperty ("version", "");
            effect->setProperty ("stability", "");
            effect->setProperty ("bundles", Array<var>());

            {
                auto author = std::make_unique<DynamicObject>();
                Node authorName (lilv_plugin_get_author_name (plugin));
                author->setProperty ("name", asString (authorName.get()));
                author->setProperty ("homepage", "");
                author->setProperty ("email", "");
                effect->setProperty ("author", var (author.release()));
            }

            effect->setProperty ("gui", buildGui (gui, *info));
            effect->setProperty ("ports", buildPorts (plugin, *info));
            effect->setProperty ("parameters", buildParameters (plugin, *info));
            effect->setProperty ("presets", buildPresets (plugin));
            effect->setProperty ("portGroups", Array<var>());

            info->effectJson = JSON::toString (var (effect.release()), true);
            return info;
        }

        int getPluginInt (const LilvPlugin* plugin, const char* prefix, const char* name)
        {
            auto predicate = uriNode (prefix, name);
            Nodes values (lilv_plugin_get_value (plugin, predicate.get()));
            const auto* v = values.first();
            return v != nullptr && lilv_node_is_int (v) ? lilv_node_as_int (v) : 0;
        }

        var buildGui (const LilvNode* gui, Info& info)
        {
            auto obj = std::make_unique<DynamicObject>();
            obj->setProperty ("resourcesDirectory", info.resourcesDirectory.getFullPathName());

            for (auto* key : { "iconTemplate", "settingsTemplate", "javascript", "stylesheet",
                               "screenshot", "thumbnail", "documentation" })
            {
                auto f = asFile (worldGet (gui, modgui, key).get());

                if (f.existsAsFile())
                {
                    info.files[key] = f;
                    obj->setProperty (key, f.getFullPathName());
                }
                else
                {
                    obj->setProperty (key, var());
                }
            }

            for (auto* key : { "brand", "label", "model", "panel", "color", "knob" })
                obj->setProperty (key, asString (worldGet (gui, modgui, key).get()));

            obj->setProperty ("discussionURL", asString (worldGet (gui, modgui, "discussionURL").get()));

            Array<var> ports;
            auto portPredicate = uriNode (modgui, "port");
            Nodes guiPorts (lilv_world_find_nodes (world, gui, portPredicate.get(), nullptr));

            guiPorts.forEach ([&] (const LilvNode* p)
            {
                auto port = std::make_unique<DynamicObject>();
                auto index = worldGet (p, lv2Core, "index");
                port->setProperty ("valid", true);
                port->setProperty ("index", index ? lilv_node_as_int (index.get()) : 0);
                port->setProperty ("symbol", asString (worldGet (p, lv2Core, "symbol").get()));
                port->setProperty ("name", asString (worldGet (p, lv2Core, "name").get()));
                ports.add (var (port.release()));
            });

            // mod-ui les fournit triés par index
            struct ByIndex
            {
                static int compareElements (const var& a, const var& b)
                {
                    return (int) a["index"] - (int) b["index"];
                }
            } sorter;
            ports.sort (sorter);
            obj->setProperty ("ports", ports);

            Array<var> monitored;
            auto monitoredPredicate = uriNode (modgui, "monitoredOutputs");
            Nodes outs (lilv_world_find_nodes (world, gui, monitoredPredicate.get(), nullptr));
            outs.forEach ([&] (const LilvNode* o)
            {
                if (auto sym = worldGet (o, lv2Core, "symbol"))
                    monitored.add (asString (sym.get()));
            });
            obj->setProperty ("monitoredOutputs", monitored);

            return var (obj.release());
        }

        var buildUnits (const LilvPlugin* plugin, const LilvPort* port)
        {
            static const std::map<String, std::array<const char*, 3>> table
            {
                { "s",       { "seconds", "%f s", "s" } },
                { "ms",      { "milliseconds", "%f ms", "ms" } },
                { "min",     { "minutes", "%f mins", "min" } },
                { "bar",     { "bars", "%f bars", "bars" } },
                { "beat",    { "beats", "%f beats", "beats" } },
                { "frame",   { "audio frames", "%f frames", "frames" } },
                { "m",       { "metres", "%f m", "m" } },
                { "cm",      { "centimetres", "%f cm", "cm" } },
                { "mm",      { "millimetres", "%f mm", "mm" } },
                { "km",      { "kilometres", "%f km", "km" } },
                { "inch",    { "inches", "%f\"", "in" } },
                { "mile",    { "miles", "%f mi", "mi" } },
                { "db",      { "decibels", "%f dB", "dB" } },
                { "pc",      { "percent", "%f%%", "%" } },
                { "coef",    { "coefficient", "* %f", "*" } },
                { "hz",      { "hertz", "%f Hz", "Hz" } },
                { "khz",     { "kilohertz", "%f kHz", "kHz" } },
                { "mhz",     { "megahertz", "%f MHz", "MHz" } },
                { "bpm",     { "beats per minute", "%f BPM", "BPM" } },
                { "oct",     { "octaves", "%f octaves", "oct" } },
                { "cent",    { "cents", "%f ct", "ct" } },
                { "semitone12TET", { "semitones", "%f semi", "semi" } },
                { "degree",  { "degrees", "%f deg", "deg" } },
                { "midiNote", { "MIDI note", "MIDI note %d", "note" } },
            };

            auto units = std::make_unique<DynamicObject>();
            units->setProperty ("label", "");
            units->setProperty ("render", "");
            units->setProperty ("symbol", "");
            units->setProperty ("_custom", false);

            auto unitPredicate = uriNode (unitsNs, "unit");
            Nodes values (lilv_port_get_value (plugin, port, unitPredicate.get()));

            if (const auto* unit = values.first())
            {
                const auto unitUri = asString (unit);

                if (unitUri.startsWith (unitsNs))
                {
                    if (auto it = table.find (unitUri.substring ((int) strlen (unitsNs))); it != table.end())
                    {
                        units->setProperty ("label", it->second[0]);
                        units->setProperty ("render", it->second[1]);
                        units->setProperty ("symbol", it->second[2]);
                    }
                }
                else if (unitUri == String (modNs) + "volts")
                {
                    units->setProperty ("label", "volts");
                    units->setProperty ("render", "%f v");
                    units->setProperty ("symbol", "v");
                }
                else
                {
                    units->setProperty ("label", asString (worldGet (unit, rdfsNs, "label").get()));
                    units->setProperty ("render", asString (worldGet (unit, unitsNs, "render").get()));
                    units->setProperty ("symbol", asString (worldGet (unit, unitsNs, "symbol").get()));
                    units->setProperty ("_custom", true);
                }
            }

            return var (units.release());
        }

        var portValue (const LilvPlugin* plugin, const LilvPort* port, const char* prefix, const char* name)
        {
            auto predicate = uriNode (prefix, name);
            Nodes values (lilv_port_get_value (plugin, port, predicate.get()));
            return values ? var (asString (values.first())) : var();
        }

        var buildPorts (const LilvPlugin* plugin, Info& info)
        {
            enum Kind { audio, control, cv, midi };
            Array<var> lists[4][2];

            auto isA = [&] (const LilvPort* port, const char* prefix, const char* cls)
            {
                auto n = uriNode (prefix, cls);
                return lilv_port_is_a (plugin, port, n.get());
            };

            auto midiNode = uriNode (midiEvent);
            const auto numPorts = lilv_plugin_get_num_ports (plugin);

            for (uint32_t i = 0; i < numPorts; ++i)
            {
                const auto* port = lilv_plugin_get_port_by_index (plugin, i);

                const bool isInput  = isA (port, lv2Core, "InputPort");
                const bool isOutput = isA (port, lv2Core, "OutputPort");

                if (isInput == isOutput)
                    continue;

                int kind = -1;
                if (isA (port, lv2Core, "AudioPort"))        kind = audio;
                else if (isA (port, lv2Core, "ControlPort")) kind = control;
                else if (isA (port, modNs, "CVPort"))        kind = cv;
                else if (isA (port, atomNs, "AtomPort") && lilv_port_supports_event (plugin, port, midiNode.get()))
                    kind = midi;

                if (kind < 0)
                    continue;

                auto obj = std::make_unique<DynamicObject>();
                const auto symbol = asString (lilv_port_get_symbol (plugin, port));
                Node nameNode (lilv_port_get_name (plugin, port));
                const auto name = asString (nameNode.get());

                obj->setProperty ("valid", true);
                obj->setProperty ("index", (int) i);
                obj->setProperty ("name", name);
                obj->setProperty ("symbol", symbol);

                auto shortName = portValue (plugin, port, lv2Core, "shortName").toString();
                obj->setProperty ("shortName", (shortName.isNotEmpty() ? shortName : name).substring (0, 16));
                obj->setProperty ("comment", portValue (plugin, port, rdfsNs, "comment").toString());
                obj->setProperty ("designation", portValue (plugin, port, lv2Core, "designation").toString());
                obj->setProperty ("groupSymbol", "");

                auto steps = portValue (plugin, port, modNs, "rangeSteps");
                if (steps.isVoid())
                    steps = portValue (plugin, port, "http://lv2plug.in/ns/ext/port-props#", "rangeSteps");
                obj->setProperty ("rangeSteps", steps.isVoid() ? 0 : steps.toString().getIntValue());

                // propriétés : dernier segment de l'URI, comme mod-ui
                Array<var> properties;
                auto propPredicate = uriNode (lv2Core, "portProperty");
                Nodes props (lilv_port_get_value (plugin, port, propPredicate.get()));
                props.forEach ([&] (const LilvNode* p)
                {
                    const auto f = fragment (asString (p));
                    if (f.isNotEmpty())
                        properties.add (f);
                });
                obj->setProperty ("properties", properties);

                // plages
                auto ranges = std::make_unique<DynamicObject>();
                Array<var> scalePoints;

                if (kind == control || kind == cv)
                {
                    LilvNode *def = nullptr, *min = nullptr, *max = nullptr;
                    lilv_port_get_range (plugin, port, &def, &min, &max);
                    const Node defOwner (def), minOwner (min), maxOwner (max);

                    // mod:minimum/mod:maximum/mod:default ont priorité pour l'affichage
                    auto readMod = [&] (const char* key, float fallback)
                    {
                        auto predicate = uriNode (modNs, key);
                        Nodes values (lilv_port_get_value (plugin, port, predicate.get()));
                        return asFloat (values.first(), fallback);
                    };

                    const bool hasRange = min != nullptr && max != nullptr;
                    float lo = hasRange ? asFloat (min, 0.0f) : (kind == cv ? -5.0f : 0.0f);
                    float hi = hasRange ? asFloat (max, 1.0f) : (kind == cv ?  5.0f : 1.0f);
                    float dv = def != nullptr ? asFloat (def, lo) : (hasRange ? lo : 0.0f);

                    if (kind == control && isInput)
                        info.controlInputs.push_back ({ symbol, lo, hi });

                    lo = readMod ("minimum", lo);
                    hi = readMod ("maximum", hi);
                    dv = readMod ("default", dv);

                    if (lo >= hi)
                        hi = lo + 1.0f;

                    if (properties.contains ("preferMomentaryOffByDefault"))
                        dv = hi;
                    else if (properties.contains ("preferMomentaryOnByDefault"))
                        dv = lo;

                    ranges->setProperty ("minimum", lo);
                    ranges->setProperty ("maximum", hi);
                    ranges->setProperty ("default", dv);

                    if (LilvScalePoints* points = lilv_port_get_scale_points (plugin, port))
                    {
                        std::map<float, String> sorted;

                        LILV_FOREACH (scale_points, it, points)
                        {
                            const auto* sp = lilv_scale_points_get (points, it);
                            const auto* label = lilv_scale_point_get_label (sp);
                            const auto* value = lilv_scale_point_get_value (sp);

                            if (label != nullptr && value != nullptr)
                                sorted[asFloat (value, 0.0f)] = asString (label);
                        }

                        for (auto& [value, label] : sorted)
                        {
                            auto sp = std::make_unique<DynamicObject>();
                            sp->setProperty ("valid", true);
                            sp->setProperty ("value", value);
                            sp->setProperty ("label", label);
                            scalePoints.add (var (sp.release()));
                        }

                        lilv_scale_points_free (points);
                    }
                }
                else
                {
                    ranges->setProperty ("minimum", 0.0f);
                    ranges->setProperty ("maximum", 1.0f);
                    ranges->setProperty ("default", 0.0f);
                }

                obj->setProperty ("ranges", var (ranges.release()));
                obj->setProperty ("scalePoints", scalePoints);
                obj->setProperty ("units", kind == control ? buildUnits (plugin, port) : buildEmptyUnits());

                lists[kind][isInput ? 0 : 1].add (var (obj.release()));
            }

            auto ports = std::make_unique<DynamicObject>();
            const char* names[] = { "audio", "control", "cv", "midi" };

            for (int k = 0; k < 4; ++k)
            {
                auto io = std::make_unique<DynamicObject>();
                io->setProperty ("input", lists[k][0]);
                io->setProperty ("output", lists[k][1]);
                ports->setProperty (names[k], var (io.release()));
            }

            return var (ports.release());
        }

        static var buildEmptyUnits()
        {
            auto units = std::make_unique<DynamicObject>();
            units->setProperty ("label", "");
            units->setProperty ("render", "");
            units->setProperty ("symbol", "");
            units->setProperty ("_custom", false);
            return var (units.release());
        }

        var buildParameters (const LilvPlugin* plugin, Info& info)
        {
            std::map<String, std::unique_ptr<DynamicObject>> params;

            for (const bool writable : { true, false })
            {
                auto predicate = uriNode (patchNs, writable ? "writable" : "readable");
                Nodes values (lilv_plugin_get_value (plugin, predicate.get()));

                values.forEach ([&] (const LilvNode* p)
                {
                    const auto uri = asString (p);

                    if (auto it = params.find (uri); it != params.end())
                    {
                        it->second->setProperty (writable ? "writable" : "readable", true);
                        return;
                    }

                    auto typePredicate = uriNode (rdfType);
                    Node type (lilv_world_get (world, p, typePredicate.get(), nullptr));

                    if (asString (type.get()) != String (lv2Core) + "Parameter")
                        return;

                    auto range = worldGet (p, rdfsNs, "range");
                    if (! range)
                        return;

                    const auto rangeUri = asString (range.get());
                    auto obj = std::make_unique<DynamicObject>();
                    obj->setProperty ("valid", true);
                    obj->setProperty ("uri", uri);
                    obj->setProperty ("readable", ! writable);
                    obj->setProperty ("writable", writable);
                    obj->setProperty ("label", asString (worldGet (p, rdfsNs, "label").get()));
                    obj->setProperty ("type", rangeUri);
                    obj->setProperty ("comment", asString (worldGet (p, rdfsNs, "comment").get()));
                    obj->setProperty ("shortName", asString (worldGet (p, lv2Core, "shortName").get()));
                    obj->setProperty ("units", buildEmptyUnits());
                    obj->setProperty ("supportedExtensions", Array<var>());

                    Array<var> fileTypes;
                    for (auto& t : StringArray::fromTokens (asString (worldGet (p, modNs, "fileTypes").get()), ",", {}))
                        if (t.trim().isNotEmpty())
                            fileTypes.add (t.trim());
                    obj->setProperty ("fileTypes", fileTypes);

                    auto ranges = std::make_unique<DynamicObject>();
                    const bool numeric = rangeUri.startsWith (atomNs)
                                          && StringArray { "Float", "Double", "Int", "Long", "Bool" }
                                                 .contains (rangeUri.substring ((int) strlen (atomNs)));

                    if (numeric)
                    {
                        const auto lo = asFloat (worldGet (p, lv2Core, "minimum").get(), 0.0f);
                        const auto hi = asFloat (worldGet (p, lv2Core, "maximum").get(), 1.0f);
                        ranges->setProperty ("minimum", lo);
                        ranges->setProperty ("maximum", hi);
                        ranges->setProperty ("default", asFloat (worldGet (p, lv2Core, "default").get(), (lo + hi) * 0.5f));
                        info.parameters.push_back ({ uri, rangeUri, lo, hi });
                    }
                    else
                    {
                        ranges->setProperty ("minimum", "");
                        ranges->setProperty ("maximum", "");
                        ranges->setProperty ("default", asString (worldGet (p, lv2Core, "default").get()));
                    }

                    obj->setProperty ("ranges", var (ranges.release()));
                    params[uri] = std::move (obj);
                });
            }

            Array<var> result;
            for (auto& [uri, obj] : params)
                result.add (var (obj.release()));
            return result;
        }

        var buildPresets (const LilvPlugin* plugin)
        {
            Array<var> result;
            auto presetClass = uriNode (presetCls);
            Nodes presets (lilv_plugin_get_related (plugin, presetClass.get()));

            presets.forEach ([&] (const LilvNode* preset)
            {
                lilv_world_load_resource (world, preset);
                auto obj = std::make_unique<DynamicObject>();
                obj->setProperty ("valid", true);
                obj->setProperty ("uri", asString (preset));
                obj->setProperty ("label", asString (worldGet (preset, rdfsNs, "label").get()));
                obj->setProperty ("path", "");
                result.add (var (obj.release()));
            });

            return result;
        }
    };

    String getLv2Uri (AudioProcessor& processor)
    {
        if (auto* instance = dynamic_cast<AudioPluginInstance*> (&processor))
        {
            const auto desc = instance->getPluginDescription();
            if (desc.pluginFormatName == "LV2")
                return desc.fileOrIdentifier;
        }

        return {};
    }
}
#endif

//==============================================================================
#if MYBAND_MODGUI
namespace
{
    /** Fichiers web embarqués (Resources/modgui, zippé à la compilation). */
    class EmbeddedFiles
    {
    public:
        static EmbeddedFiles& get()
        {
            static EmbeddedFiles files;
            return files;
        }

        std::optional<MemoryBlock> read (const String& path)
        {
            const ScopedLock sl (lock);

            if (const auto* entry = zip.getEntry (path))
                if (std::unique_ptr<InputStream> in { zip.createStreamForEntry (*entry) })
                {
                    MemoryBlock mb;
                    in->readIntoMemoryBlock (mb);
                    return mb;
                }

            return std::nullopt;
        }

    private:
        CriticalSection lock;
        MemoryInputStream stream { ModGuiData::modgui_zip, (size_t) ModGuiData::modgui_zipSize, false };
        ZipFile zip { stream };
    };

    String mimeTypeFor (const String& path)
    {
        static const std::map<String, String> types
        {
            { "html", "text/html" }, { "htm", "text/html" }, { "js", "text/javascript" },
            { "css", "text/css" }, { "json", "application/json" }, { "png", "image/png" },
            { "jpg", "image/jpeg" }, { "jpeg", "image/jpeg" }, { "gif", "image/gif" },
            { "svg", "image/svg+xml" }, { "woff", "font/woff" }, { "woff2", "font/woff2" },
            { "ttf", "font/ttf" }, { "otf", "font/otf" }, { "wasm", "application/wasm" },
            { "pdf", "application/pdf" }, { "txt", "text/plain" },
        };

        const auto ext = path.fromLastOccurrenceOf (".", false, false).toLowerCase();
        if (auto it = types.find (ext); it != types.end())
            return it->second;
        return "application/octet-stream";
    }

    WebBrowserComponent::Resource makeResource (const MemoryBlock& mb, const String& mime)
    {
        WebBrowserComponent::Resource r;
        r.data.resize (mb.getSize());
        std::memcpy (r.data.data(), mb.getData(), mb.getSize());
        r.mimeType = mime;
        return r;
    }

    std::optional<WebBrowserComponent::Resource> fileResource (const File& f, const String& mime = {})
    {
        if (! f.existsAsFile())
            return std::nullopt;

        MemoryBlock mb;
        if (! f.loadFileAsData (mb))
            return std::nullopt;

        return makeResource (mb, mime.isNotEmpty() ? mime : mimeTypeFor (f.getFileName()));
    }

    /** Fichier `relative` du dossier `root`, sans permettre d'en sortir. */
    File childFile (const File& root, const String& relative)
    {
        const auto f = root.getChildFile (relative);
        return f.isAChildOf (root) ? f : File();
    }

    std::optional<WebBrowserComponent::Resource> serve (const Info& info, const String& rawPath)
    {
        auto path = URL::removeEscapeChars (rawPath.upToFirstOccurrenceOf ("?", false, false));

        if (path == "/" || path.isEmpty())
            path = "/myband/host.html";

        if (path == "/effect/get")
        {
            MemoryBlock mb (info.effectJson.toRawUTF8(), info.effectJson.getNumBytesAsUTF8());
            return makeResource (mb, "application/json");
        }

        if (path.startsWith ("/effect/file/custom/"))
            return fileResource (childFile (info.resourcesDirectory, path.fromFirstOccurrenceOf ("/effect/file/custom/", false, false)));

        if (path.startsWith ("/effect/file/"))
        {
            const auto prop = path.fromFirstOccurrenceOf ("/effect/file/", false, false);
            if (auto it = info.files.find (prop); it != info.files.end())
            {
                // les modèles et scripts sont lus comme du texte par modgui.js
                const bool text = prop == "iconTemplate" || prop == "settingsTemplate"
                                   || prop == "stylesheet" || prop == "javascript";
                return fileResource (it->second, text ? "text/plain; charset=utf-8" : String());
            }
            return std::nullopt;
        }

        if (path.startsWith ("/resources/"))
        {
            const auto relative = path.fromFirstOccurrenceOf ("/resources/", false, false);

            if (auto r = fileResource (childFile (info.resourcesDirectory, relative)))
                return r;
        }

        if (auto mb = EmbeddedFiles::get().read (path.substring (1)))
            return makeResource (*mb, mimeTypeFor (path));

        return std::nullopt;
    }

    //==============================================================================
    class ModGuiEditor : public AudioProcessorEditor,
                         private Timer
    {
    public:
        ModGuiEditor (AudioProcessor& p, std::shared_ptr<const Info> infoIn,
                      std::function<bool()> getBypassIn, std::function<void (bool)> setBypassIn)
            : AudioProcessorEditor (p),
              info (std::move (infoIn)),
              getBypass (std::move (getBypassIn)),
              setBypass (std::move (setBypassIn)),
              browser (makeOptions())
        {
            for (auto* param : p.getParameters())
            {
                if (auto* hosted = dynamic_cast<HostedAudioProcessorParameter*> (param))
                {
                    const auto id = hosted->getParameterID();
                    if (id.startsWith ("sym:"))
                        portParams[id.substring (4)] = param;
                    else if (id.startsWith ("des:"))
                        patchParams[id.substring (4)] = param;
                }
            }

            addAndMakeVisible (browser);
            setSize (480, 320);
            browser.goToURL (WebBrowserComponent::getResourceProviderRoot());
        }

        ~ModGuiEditor() override
        {
            stopTimer();
        }

        void resized() override
        {
            browser.setBounds (getLocalBounds());
        }

    private:
        std::shared_ptr<const Info> info;
        std::function<bool()> getBypass;
        std::function<void (bool)> setBypass;
        std::map<String, AudioProcessorParameter*> portParams, patchParams;
        std::map<String, float> lastSent;
        bool ready = false;
        WebBrowserComponent browser;

        WebBrowserComponent::Options makeOptions()
        {
            auto infoCopy = info;

            return WebBrowserComponent::Options{}
                .withNativeIntegrationEnabled()
                .withKeepPageLoadedWhenBrowserIsHidden()
                .withInitialisationData ("sampleRate", processor.getSampleRate() > 0 ? processor.getSampleRate() : 48000.0)
                .withInitialisationData ("bypassed", getBypass != nullptr && getBypass())
                .withResourceProvider ([infoCopy] (const String& path) { return serve (*infoCopy, path); })
                .withEventListener ("myband:change",   [this] (const var& e) { portChanged (e["symbol"].toString(), (float) e["value"]); })
                .withEventListener ("myband:patchSet", [this] (const var& e) { patchChanged (e["uri"].toString(), e["value"]); })
                .withEventListener ("myband:size",     [this] (const var& e) { pageResized ((int) e["width"], (int) e["height"]); })
                .withEventListener ("myband:ready",    [this] (const var&)   { modGuiLog ("page prête"_u); ready = true; lastSent.clear(); startTimerHz (30); timerCallback(); })
                .withEventListener ("myband:log",      [] (const var& e) { modGuiLog (e["message"].toString()); });
        }

        const PortConversion* findPort (const String& symbol) const
        {
            for (auto& p : info->controlInputs)
                if (p.symbol == symbol)
                    return &p;
            return nullptr;
        }

        void portChanged (const String& symbol, float value)
        {
            if (symbol == ":bypass")
            {
                if (setBypass != nullptr)
                    setBypass (value > 0.5f);
                lastSent[symbol] = value;
                return;
            }

            auto it = portParams.find (symbol);
            const auto* conv = findPort (symbol);

            if (it == portParams.end() || conv == nullptr)
                return;

            const auto normalised = jlimit (0.0f, 1.0f, (value - conv->min) / jmax (1.0e-9f, conv->max - conv->min));
            lastSent[symbol] = value;   // la page affiche déjà cette valeur

            it->second->beginChangeGesture();
            it->second->setValueNotifyingHost (normalised);
            it->second->endChangeGesture();
        }

        void patchChanged (const String& uri, const var& value)
        {
            auto it = patchParams.find (uri);

            if (it == patchParams.end())
            {
                modGuiLog ("paramètre patch non pris en charge : "_u + uri);
                return;
            }

            for (auto& p : info->parameters)
            {
                if (p.uri == uri)
                {
                    const auto v = (float) (double) value;
                    it->second->setValueNotifyingHost (jlimit (0.0f, 1.0f, (v - p.min) / jmax (1.0e-9f, p.max - p.min)));
                    lastSent["patch:" + uri] = v;
                }
            }
        }

        void pageResized (int w, int h)
        {
            modGuiLog ("taille de la pédale : "_u + String (w) + " x " + String (h));

            if (auto* display = Desktop::getInstance().getDisplays().getPrimaryDisplay())
            {
                const auto area = display->userArea;
                w = jmin (w, area.getWidth() - 40);
                h = jmin (h, area.getHeight() - 80);
            }

            setSize (jmax (120, w), jmax (80, h));
        }

        void send (const char* event, const char* key, const String& id, float value)
        {
            if (auto it = lastSent.find (id); it != lastSent.end() && std::abs (it->second - value) < 1.0e-6f)
                return;

            lastSent[id] = value;

            auto obj = std::make_unique<DynamicObject>();
            obj->setProperty (key, id.startsWith ("patch:") ? id.substring (6) : id);
            obj->setProperty ("value", value);
            if (id.startsWith ("patch:"))
                obj->setProperty ("type", "http://lv2plug.in/ns/ext/atom#Float");
            browser.emitEventIfBrowserIsVisible (event, var (obj.release()));
        }

        void timerCallback() override
        {
            if (! ready)
                return;

            for (auto& conv : info->controlInputs)
                if (auto it = portParams.find (conv.symbol); it != portParams.end())
                    send ("myband:port", "symbol", conv.symbol, conv.min + it->second->getValue() * (conv.max - conv.min));

            for (auto& p : info->parameters)
                if (auto it = patchParams.find (p.uri); it != patchParams.end())
                    send ("myband:patch", "uri", "patch:" + p.uri, p.min + it->second->getValue() * (p.max - p.min));

            if (getBypass != nullptr)
                send ("myband:port", "symbol", ":bypass", getBypass() ? 1.0f : 0.0f);
        }

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ModGuiEditor)
    };
}
#endif

//==============================================================================
bool ModGui::isSupported()
{
    return MYBAND_MODGUI != 0;
}

void ModGui::setSearchPaths ([[maybe_unused]] const FileSearchPath& paths)
{
   #if JUCE_PLUGINHOST_LV2
    Database::get().setSearchPaths (paths);
   #endif
}

bool ModGui::hasModGui ([[maybe_unused]] const String& uri)
{
   #if JUCE_PLUGINHOST_LV2
    return uri.isNotEmpty() && Database::get().find (uri) != nullptr;
   #else
    return false;
   #endif
}

bool ModGui::hasModGui ([[maybe_unused]] AudioProcessor& processor)
{
   #if JUCE_PLUGINHOST_LV2
    return hasModGui (getLv2Uri (processor));
   #else
    return false;
   #endif
}

std::unique_ptr<AudioProcessorEditor> ModGui::createEditor ([[maybe_unused]] AudioProcessor& processor,
                                                            [[maybe_unused]] std::function<bool()> getBypass,
                                                            [[maybe_unused]] std::function<void (bool)> setBypass)
{
   #if MYBAND_MODGUI
    if (auto info = Database::get().find (getLv2Uri (processor)))
        return std::make_unique<ModGuiEditor> (processor, std::move (info), std::move (getBypass), std::move (setBypass));
   #endif
    return nullptr;
}

void ModGui::setLogger (std::function<void (const String&)> logger)
{
    modGuiLogger() = std::move (logger);
}

String ModGui::getEffectJson ([[maybe_unused]] const String& uri)
{
   #if JUCE_PLUGINHOST_LV2
    if (auto info = Database::get().find (uri))
        return info->effectJson;
   #endif
    return {};
}
