#include "ModGui.h"
#include "Utf8.h"

#if JUCE_PLUGINHOST_LV2
 #include <lilv/lilv.h>
 #include <lv2/atom/atom.h>
 #include <lv2/atom/forge.h>
 #include <lv2/atom/util.h>
 #include <lv2/patch/patch.h>
#endif

// Windows : il faut WebView2 (JUCE_USE_WIN_WEBVIEW2), activé par CMake quand le paquet est trouvé
#if JUCE_WEB_BROWSER && JUCE_WEB_BROWSER_RESOURCE_PROVIDER_AVAILABLE && JUCE_PLUGINHOST_LV2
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
        std::map<uint32_t, String> controlOutputs;   // index → symbol
        int controlAtomPort = -1;                    // port atom qui reçoit les messages patch
        bool hasModGui = false;
        std::map<String, String> pathParameters;     // uri → types de fichiers MOD (ex. "aidadspmodel")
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

            // Les plugins sans modgui sont décrits aussi : MyBand leur renvoie leurs fichiers
            auto info = std::make_shared<Info>();
            info->uri = uri;
            info->resourcesDirectory = resources;
            info->hasModGui = gui != nullptr;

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

            effect->setProperty ("gui", gui != nullptr ? buildGui (gui, *info) : var (new DynamicObject()));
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
            int controlAtomScore = 0;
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

                // Port atom de contrôle : celui désigné lv2:control, sinon le premier port atom
                // d'entrée qui accepte les messages patch, sinon le premier port atom d'entrée.
                if (isInput && isA (port, atomNs, "AtomPort"))
                {
                    auto patchMessage = uriNode (patchNs, "Message");
                    const auto designation = portValue (plugin, port, lv2Core, "designation").toString();
                    const int score = designation == String (lv2Core) + "control" ? 3
                                    : lilv_port_supports_event (plugin, port, patchMessage.get()) ? 2 : 1;

                    if (score > controlAtomScore)
                    {
                        controlAtomScore = score;
                        info.controlAtomPort = (int) i;
                    }
                }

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

                if (kind == control && isOutput)
                    info.controlOutputs[i] = symbol;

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

                    if (writable && rangeUri == String (atomNs) + "Path")
                        info.pathParameters[uri] = asString (worldGet (p, modNs, "fileTypes").get());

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

    //==============================================================================
    // Messages patch (patch:Set / patch:Get) échangés avec le plugin

    /** LV2_URID_Map qui passe par la table de l'instance JUCE. */
    struct UridMap
    {
        explicit UridMap (AudioPluginInstance& p) : instance (p)
        {
            map.handle = this;
            map.map = [] (LV2_URID_Map_Handle h, const char* uri) -> LV2_URID
            {
                return LV2PluginFormat::mapUri (static_cast<UridMap*> (h)->instance, uri);
            };
        }

        LV2_URID operator() (const char* uri) { return map.map (map.handle, uri); }

        AudioPluginInstance& instance;
        LV2_URID_Map map {};
    };

    using ValueWriter = std::function<void (LV2_Atom_Forge&)>;

    /** Écrit un objet patch (patch:Set avec valeur, ou patch:Get sans) sur le port de contrôle. */
    bool writePatch (AudioPluginInstance& p, int port, const char* otype, const String& property, const ValueWriter& writeValue)
    {
        if (port < 0)
            return false;

        UridMap urids (p);
        std::vector<uint8_t> buffer (65536);

        LV2_Atom_Forge forge;
        lv2_atom_forge_init (&forge, &urids.map);
        lv2_atom_forge_set_buffer (&forge, buffer.data(), buffer.size());

        LV2_Atom_Forge_Frame frame;
        if (lv2_atom_forge_object (&forge, &frame, 0, urids (otype)) == 0)
            return false;

        lv2_atom_forge_key (&forge, urids (LV2_PATCH__property));
        lv2_atom_forge_urid (&forge, urids (property.toRawUTF8()));

        if (writeValue != nullptr)
        {
            lv2_atom_forge_key (&forge, urids (LV2_PATCH__value));
            writeValue (forge);
        }

        lv2_atom_forge_pop (&forge, &frame);

        const auto* atom = reinterpret_cast<const LV2_Atom*> (buffer.data());
        return LV2PluginFormat::writeToPort (p, (uint32_t) port, lv2_atom_total_size (atom),
                                             urids (LV2_ATOM__eventTransfer), buffer.data());
    }

    bool writePathPatch (AudioPluginInstance& p, int port, const String& property, const File& file)
    {
        const auto path = file.getFullPathName();
        return writePatch (p, port, LV2_PATCH__Set, property, [&] (LV2_Atom_Forge& forge)
        {
            lv2_atom_forge_path (&forge, path.toRawUTF8(), (uint32_t) path.getNumBytesAsUTF8());
        });
    }

    /** Valeur d'un patch:Set envoyé par le plugin, au format des types de modgui.js. */
    struct PatchValue
    {
        String property;
        String type;    // 'p' chemin, 's' texte, 'u' URI, 'f' float, 'g' double, 'i' int, 'l' long, 'b' booléen
        var value;
    };

    std::optional<PatchValue> readPatchSet (AudioPluginInstance& p, const void* data, uint32_t size)
    {
        if (size < sizeof (LV2_Atom))
            return std::nullopt;

        const auto* atom = static_cast<const LV2_Atom*> (data);

        if (lv2_atom_total_size (atom) > size)
            return std::nullopt;

        UridMap urids (p);

        if (atom->type != urids (LV2_ATOM__Object) && atom->type != urids (LV2_ATOM__Resource)
             && atom->type != urids (LV2_ATOM__Blank))
            return std::nullopt;

        const auto* object = reinterpret_cast<const LV2_Atom_Object*> (atom);

        if (object->body.otype != urids (LV2_PATCH__Set))
            return std::nullopt;

        const LV2_Atom* property = nullptr;
        const LV2_Atom* value = nullptr;
        lv2_atom_object_get (object, urids (LV2_PATCH__property), &property, urids (LV2_PATCH__value), &value, 0);

        if (property == nullptr || value == nullptr || property->type != urids (LV2_ATOM__URID))
            return std::nullopt;

        PatchValue result;
        result.property = LV2PluginFormat::unmapUri (p, reinterpret_cast<const LV2_Atom_URID*> (property)->body);

        const auto* body = LV2_ATOM_BODY_CONST (value);
        const auto type = value->type;

        auto text = [&]
        {
            const auto* chars = static_cast<const char*> (body);
            return String::fromUTF8 (chars, (int) strnlen (chars, value->size));
        };

        if      (type == urids (LV2_ATOM__Path))                                { result.type = "p"; result.value = text(); }
        else if (type == urids (LV2_ATOM__String))                              { result.type = "s"; result.value = text(); }
        else if (type == urids (LV2_ATOM__URI))                                 { result.type = "u"; result.value = text(); }
        else if (type == urids (LV2_ATOM__Float)  && value->size >= 4)          { result.type = "f"; result.value = readUnaligned<float>   (body); }
        else if (type == urids (LV2_ATOM__Double) && value->size >= 8)          { result.type = "g"; result.value = readUnaligned<double>  (body); }
        else if (type == urids (LV2_ATOM__Int)    && value->size >= 4)          { result.type = "i"; result.value = readUnaligned<int32_t> (body); }
        else if (type == urids (LV2_ATOM__Long)   && value->size >= 8)          { result.type = "l"; result.value = (int64) readUnaligned<int64_t> (body); }
        else if (type == urids (LV2_ATOM__Bool)   && value->size >= 4)          { result.type = "b"; result.value = readUnaligned<int32_t> (body) != 0 ? 1 : 0; }
        else return std::nullopt;

        return result;
    }

    //==============================================================================
    // Fichiers des plugins (types de fichiers de MOD et dossiers « user-files »)

    struct FileType
    {
        const char* type;
        const char* folder;      // sous-dossier des user-files de MOD
        StringArray extensions;  // vide : toutes
    };

    const std::vector<FileType>& getFileTypes()
    {
        static const StringArray audio { ".aif", ".aifc", ".aiff", ".au", ".bwf", ".flac", ".oga", ".ogg", ".opus",
                                         ".w64", ".wav", ".mp3", ".aac", ".m4a", ".wma" };
        static const StringArray hqAudio { ".aif", ".aifc", ".aiff", ".flac", ".w64", ".wav" };

        static const std::vector<FileType> types
        {
            { "audioloop",      "Audio Loops",          audio },
            { "audiorecording", "Audio Recordings",     audio },
            { "audiosample",    "Audio Samples",        audio },
            { "audiotrack",     "Audio Tracks",         audio },
            { "cabsim",         "Speaker Cabinets IRs", hqAudio },
            { "h2drumkit",      "Hydrogen Drumkits",    { ".h2drumkit" } },
            { "ir",             "Reverb IRs",           hqAudio },
            { "midiclip",       "MIDI Clips",           { ".mid", ".midi" } },
            { "midisong",       "MIDI Songs",           { ".mid", ".midi" } },
            { "sf2",            "SF2 Instruments",      { ".sf2", ".sf3" } },
            { "sfz",            "SFZ Instruments",      { ".sfz" } },
            { "aidadspmodel",   "Aida DSP Models",      { ".aidax", ".json" } },
            { "nammodel",       "NAM Models",           { ".nam" } },
        };

        return types;
    }

    /** Dossiers « user-files » d'une installation MOD (MODEP, mod-desktop…) présents sur la machine. */
    Array<File> getModUserFilesFolders()
    {
        Array<File> result;

        auto add = [&] (const File& f)
        {
            if (f.isDirectory() && ! result.contains (f))
                result.add (f);
        };

        const auto env = SystemStats::getEnvironmentVariable ("MOD_USER_FILES_DIR", {});
        if (env.isNotEmpty())
            add (File (env));

       #if JUCE_LINUX
        add (File ("/var/modep/user-files"));
        add (File ("/data/user-files"));
       #endif
        add (File::getSpecialLocation (File::userDocumentsDirectory).getChildFile ("MOD Desktop").getChildFile ("user-files"));
        return result;
    }

    StringArray extensionsForTypes (const StringArray& types)
    {
        StringArray exts;

        for (auto& t : types)
            for (auto& ft : getFileTypes())
                if (t == ft.type)
                    exts.addArray (ft.extensions);

        exts.removeDuplicates (true);
        return exts;
    }

    /** Réponse de /files/list au format de mod-ui : fichiers du projet d'abord, puis ceux de MOD. */
    var listFiles (const String& typesCsv, const File& projectFolder)
    {
        const auto types = StringArray::fromTokens (typesCsv, ",", {});
        const auto exts = extensionsForTypes (types);
        Array<var> files;
        StringArray seen;

        auto scan = [&] (const File& dir, const String& filetype)
        {
            if (! dir.isDirectory())
                return;

            auto found = dir.findChildFiles (File::findFiles, true);
            found.sort();

            for (auto& f : found)
            {
                if (f.getFileName().startsWithChar ('.'))
                    continue;

                if (exts.size() > 0 && ! exts.contains (f.getFileExtension().toLowerCase()))
                    continue;

                if (seen.contains (f.getFullPathName()))
                    continue;

                seen.add (f.getFullPathName());

                auto obj = std::make_unique<DynamicObject>();
                obj->setProperty ("fullname", f.getFullPathName());
                obj->setProperty ("basename", f.getFileName());
                obj->setProperty ("filetype", filetype);
                files.add (var (obj.release()));
            }
        };

        scan (projectFolder, types[0]);

        for (auto& root : getModUserFilesFolders())
            for (auto& t : types)
                for (auto& ft : getFileTypes())
                    if (t == ft.type)
                        scan (root.getChildFile (ft.folder), t);

        auto result = std::make_unique<DynamicObject>();
        result->setProperty ("ok", true);
        result->setProperty ("files", files);
        return var (result.release());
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

    WebBrowserComponent::Resource makeResource (const void* data, size_t size, const String& mime)
    {
        WebBrowserComponent::Resource r;
        r.data.resize (size);
        std::memcpy (r.data.data(), data, size);
        r.mimeType = mime;
        return r;
    }

    WebBrowserComponent::Resource makeResource (const String& text, const String& mime)
    {
        return makeResource (text.toRawUTF8(), text.getNumBytesAsUTF8(), mime);
    }

    std::optional<WebBrowserComponent::Resource> fileResource (const File& f, const String& mime = {})
    {
        if (! f.existsAsFile())
            return std::nullopt;

        MemoryBlock mb;
        if (! f.loadFileAsData (mb))
            return std::nullopt;

        return makeResource (mb.getData(), mb.getSize(), mime.isNotEmpty() ? mime : mimeTypeFor (f.getFileName()));
    }

    /** Fichier `relative` du dossier `root`, sans permettre d'en sortir. */
    File childFile (const File& root, const String& relative)
    {
        const auto f = root.getChildFile (relative);
        return f.isAChildOf (root) ? f : File();
    }

    /** Dossier des fichiers du projet, lu par le fournisseur de ressources (autre thread possible). */
    struct SharedFolder
    {
        void set (const File& f)  { const ScopedLock sl (lock); folder = f; }
        File get() const          { const ScopedLock sl (lock); return folder; }

        CriticalSection lock;
        File folder;
    };

    std::optional<WebBrowserComponent::Resource> serve (const Info& info, const SharedFolder& projectFolder, const String& rawPath)
    {
        auto path = URL::removeEscapeChars (rawPath.upToFirstOccurrenceOf ("?", false, false));

        if (path == "/" || path.isEmpty())
            path = "/myband/host.html";

        if (path == "/effect/get")
            return makeResource (info.effectJson, "application/json");

        // modgui.js (modifié) y met les types de fichiers : /files/list/<type1,type2>
        if (path.startsWith ("/files/list/"))
            return makeResource (JSON::toString (listFiles (path.fromFirstOccurrenceOf ("/files/list/", false, false),
                                                            projectFolder.get()), true),
                                 "application/json");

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
            return makeResource (mb->getData(), mb->getSize(), mimeTypeFor (path));

        return std::nullopt;
    }

    //==============================================================================
    class ModGuiEditor : public AudioProcessorEditor,
                         private Timer,
                         private LV2PluginFormat::ExternalUi
    {
    public:
        ModGuiEditor (AudioPluginInstance& p, std::shared_ptr<const Info> infoIn, ModGui::EditorContext ctx)
            : AudioProcessorEditor (p),
              instance (p),
              info (std::move (infoIn)),
              context (std::move (ctx)),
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

            updateFilesFolder();
            addAndMakeVisible (browser);
            setSize (480, 320);
            browser.goToURL (WebBrowserComponent::getResourceProviderRoot());
        }

        ~ModGuiEditor() override
        {
            stopTimer();
            LV2PluginFormat::detachExternalUi (instance, *this);
        }

        void resized() override
        {
            browser.setBounds (getLocalBounds());
        }

    private:
        AudioPluginInstance& instance;
        std::shared_ptr<const Info> info;
        ModGui::EditorContext context;
        std::shared_ptr<SharedFolder> filesFolder = std::make_shared<SharedFolder>();
        std::map<String, AudioProcessorParameter*> portParams, patchParams;
        std::map<String, float> lastSent;
        std::map<uint32_t, float> lastOutputs;
        std::unique_ptr<FileChooser> chooser;
        bool ready = false;
        WebBrowserComponent browser;

        WebBrowserComponent::Options makeOptions()
        {
            auto infoCopy = info;
            auto folder = filesFolder;

            auto options = WebBrowserComponent::Options{}
                .withNativeIntegrationEnabled()
                .withKeepPageLoadedWhenBrowserIsHidden()
                .withInitialisationData ("sampleRate", processor.getSampleRate() > 0 ? processor.getSampleRate() : 48000.0)
                .withInitialisationData ("bypassed", context.getBypass != nullptr && context.getBypass())
                .withInitialisationData ("selfTest", context.selfTest)
                .withResourceProvider ([infoCopy, folder] (const String& path) { return serve (*infoCopy, *folder, path); })
                .withEventListener ("myband:change",   [this] (const var& e) { portChanged (e["symbol"].toString(), (float) e["value"]); })
                .withEventListener ("myband:patchSet", [this] (const var& e) { patchChanged (e["uri"].toString(), e["type"].toString(), e["value"]); })
                .withEventListener ("myband:patchGet", [this] (const var& e) { writePatch (instance, info->controlAtomPort, LV2_PATCH__Get, e["uri"].toString(), {}); })
                .withEventListener ("myband:browse",   [this] (const var& e) { browse (e["uri"].toString()); })
                .withEventListener ("myband:size",     [this] (const var& e) { pageResized ((int) e["width"], (int) e["height"]); })
                .withEventListener ("myband:ready",    [this] (const var&)   { pageReady(); })
                .withEventListener ("myband:log",      [] (const var& e) { modGuiLog (e["message"].toString()); });

           #if JUCE_WINDOWS
            options = options.withBackend (WebBrowserComponent::Options::Backend::webview2)
                             .withWinWebView2Options (WebBrowserComponent::Options::WinWebView2{}
                                 .withUserDataFolder (File::getSpecialLocation (File::userApplicationDataDirectory)
                                                         .getChildFile ("MyBand").getChildFile ("WebView2")));
           #endif

            return options;
        }

        void emit (const char* event, std::unique_ptr<DynamicObject> obj)
        {
            browser.emitEventIfBrowserIsVisible (event, var (obj.release()));
        }

        void pageReady()
        {
            modGuiLog ("page prête"_u);
            ready = true;
            lastSent.clear();
            lastOutputs.clear();

            // On reçoit désormais ce que le plugin envoie à son interface (sorties, patch:Set)
            LV2PluginFormat::attachExternalUi (instance, *this);

            // et on lui demande la valeur actuelle de ses paramètres fichier
            for (auto& [uri, types] : info->pathParameters)
                writePatch (instance, info->controlAtomPort, LV2_PATCH__Get, uri, {});

            startTimerHz (30);
            timerCallback();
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
                if (context.setBypass != nullptr)
                    context.setBypass (value > 0.5f);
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

        void patchChanged (const String& uri, const String& type, const var& value)
        {
            if (type == "p")
            {
                setPath (uri, File (value.toString()));
                return;
            }

            for (auto& p : info->parameters)
            {
                if (p.uri != uri)
                    continue;

                const auto v = (float) (double) value;

                if (auto it = patchParams.find (uri); it != patchParams.end())
                {
                    it->second->setValueNotifyingHost (jlimit (0.0f, 1.0f, (v - p.min) / jmax (1.0e-9f, p.max - p.min)));
                    lastSent["patch:" + uri] = v;
                    return;
                }
            }

            modGuiLog ("paramètre patch non pris en charge : "_u + uri);
        }

        /** Le fichier choisi est copié dans le projet (si MyBand le demande) puis envoyé au plugin. */
        void setPath (const String& uri, File file)
        {
            if (! file.existsAsFile())
                return;

            if (context.importFile != nullptr)
                file = context.importFile (uri, file);

            writePathPatch (instance, info->controlAtomPort, uri, file);

            auto obj = std::make_unique<DynamicObject>();
            obj->setProperty ("uri", uri);
            obj->setProperty ("type", "p");
            obj->setProperty ("value", file.getFullPathName());
            emit ("myband:patch", std::move (obj));
        }

        void browse (const String& uri)
        {
            const auto types = StringArray::fromTokens (info->pathParameters.count (uri) ? info->pathParameters.at (uri) : String(), ",", {});
            StringArray patterns;
            for (auto& ext : extensionsForTypes (types))
                patterns.add ("*" + ext);

            auto start = filesFolder->get();
            if (! start.isDirectory())
                start = File::getSpecialLocation (File::userHomeDirectory);

            chooser = std::make_unique<FileChooser> ("Choisir un fichier pour le plugin", start,
                                                     patterns.isEmpty() ? String ("*") : patterns.joinIntoString (";"));

            chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles,
                                  [this, uri] (const FileChooser& fc)
                                  {
                                      const auto f = fc.getResult();
                                      if (f.existsAsFile())
                                          setPath (uri, f);
                                  });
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
                obj->setProperty ("type", "f");
            emit (event, std::move (obj));
        }

        void updateFilesFolder()
        {
            if (context.getFilesFolder != nullptr)
                filesFolder->set (context.getFilesFolder());
        }

        void timerCallback() override
        {
            if (! ready)
                return;

            updateFilesFolder();

            for (auto& conv : info->controlInputs)
                if (auto it = portParams.find (conv.symbol); it != portParams.end())
                    send ("myband:port", "symbol", conv.symbol, conv.min + it->second->getValue() * (conv.max - conv.min));

            for (auto& p : info->parameters)
                if (auto it = patchParams.find (p.uri); it != patchParams.end())
                    send ("myband:patch", "uri", "patch:" + p.uri, p.min + it->second->getValue() * (p.max - p.min));

            if (context.getBypass != nullptr)
                send ("myband:port", "symbol", ":bypass", context.getBypass() ? 1.0f : 0.0f);

            // demande au plugin ses valeurs de sortie (elles arrivent dans portEvent)
            LV2PluginFormat::updateExternalUi (instance);
        }

        //==============================================================================
        void portEvent (uint32_t portIndex, uint32_t size, uint32_t protocol, const void* data) override
        {
            if (! ready)
                return;

            if (protocol == 0)
            {
                auto it = info->controlOutputs.find (portIndex);

                if (it == info->controlOutputs.end() || size < sizeof (float))
                    return;

                const auto value = readUnaligned<float> (data);

                if (auto last = lastOutputs.find (portIndex); last != lastOutputs.end() && std::abs (last->second - value) < 1.0e-6f)
                    return;

                if (lastOutputs.find (portIndex) == lastOutputs.end())
                    modGuiLog ("sortie " + it->second + " = " + String (value));

                lastOutputs[portIndex] = value;

                auto obj = std::make_unique<DynamicObject>();
                obj->setProperty ("symbol", it->second);
                obj->setProperty ("value", value);
                emit ("myband:output", std::move (obj));
                return;
            }

            if (protocol != LV2PluginFormat::mapUri (instance, LV2_ATOM__eventTransfer))
                return;

            if (auto patch = readPatchSet (instance, data, size))
            {
                modGuiLog ("patch:Set du plugin : " + patch->property + " = " + patch->value.toString());

                auto obj = std::make_unique<DynamicObject>();
                obj->setProperty ("uri", patch->property);
                obj->setProperty ("type", patch->type);
                obj->setProperty ("value", patch->value);
                emit ("myband:patch", std::move (obj));
            }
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
    if (uri.isEmpty())
        return false;

    auto info = Database::get().find (uri);
    return info != nullptr && info->hasModGui;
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
                                                            [[maybe_unused]] EditorContext context)
{
   #if MYBAND_MODGUI
    if (auto* instance = dynamic_cast<AudioPluginInstance*> (&processor))
        if (auto info = Database::get().find (getLv2Uri (processor)); info != nullptr && info->hasModGui)
            return std::make_unique<ModGuiEditor> (*instance, std::move (info), std::move (context));
   #endif
    return nullptr;
}

bool ModGui::sendPathParameter ([[maybe_unused]] AudioProcessor& processor,
                                [[maybe_unused]] const String& uri,
                                [[maybe_unused]] const File& file)
{
   #if JUCE_PLUGINHOST_LV2
    if (auto* instance = dynamic_cast<AudioPluginInstance*> (&processor))
        if (auto info = Database::get().find (getLv2Uri (processor)))
            return writePathPatch (*instance, info->controlAtomPort, uri, file);
   #endif
    return false;
}

std::map<String, String> ModGui::getPathParameters ([[maybe_unused]] AudioProcessor& processor)
{
   #if JUCE_PLUGINHOST_LV2
    if (auto info = Database::get().find (getLv2Uri (processor)))
        return info->pathParameters;
   #endif
    return {};
}

void ModGui::setLogger (std::function<void (const String&)> logger)
{
    modGuiLogger() = std::move (logger);
}

String ModGui::getEffectJson ([[maybe_unused]] const String& uri)
{
   #if JUCE_PLUGINHOST_LV2
    if (auto info = Database::get().find (uri); info != nullptr && info->hasModGui)
        return info->effectJson;
   #endif
    return {};
}
