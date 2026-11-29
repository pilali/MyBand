#include "LoopBrowser.h"
#include "Platform.h"
#include "Utf8.h"

using namespace juce;

LoopBrowser::LoopBrowser (AppContext& c) : ctx (c)
{
    title.setText ("Boucles", dontSendNotification);
    title.setFont (Theme::font (18.0f, true));
    addAndMakeVisible (title);

    search.setTextToShowWhenEmpty ("Rechercher", Theme::textDim);
    search.setFont (Theme::font (14.0f));
    search.onTextChange = [this] { applyFilter(); };
    addAndMakeVisible (search);

    addAndMakeVisible (categoryHolder);

    list.setRowHeight (38);
    list.setColour (ListBox::backgroundColourId, Theme::panel);
    list.setMultipleSelectionEnabled (false);
    addAndMakeVisible (list);

    foldersButton.onClick = [this] { showFoldersMenu(); };
    addAndMakeVisible (foldersButton);

    status.setFont (Theme::font (12.0f));
    status.setColour (Label::textColourId, Theme::textDim);
    addAndMakeVisible (status);

    ctx.loops.addChangeListener (this);
    refresh();
}

LoopBrowser::~LoopBrowser()
{
    ctx.loops.removeChangeListener (this);
}

void LoopBrowser::visibilityChanged()
{
    if (! isVisible() && previewRow >= 0)
    {
        ctx.engine.stopPreview();
        previewRow = -1;
    }
}

void LoopBrowser::changeListenerCallback (ChangeBroadcaster*)
{
    refresh();
}

void LoopBrowser::refresh()
{
    all = ctx.loops.getLoops();
    rebuildCategories();
    applyFilter();
}

void LoopBrowser::rebuildCategories()
{
    categoryButtons.clear();
    StringArray cats { "Tout" };
    cats.addArray (ctx.loops.getCategories());

    if (! cats.contains (currentCategory))
        currentCategory = "Tout";

    for (auto& cat : cats)
    {
        auto* b = categoryButtons.add (new TextButton (cat));
        b->setClickingTogglesState (false);
        b->setToggleState (cat == currentCategory, dontSendNotification);
        b->setColour (TextButton::buttonColourId, Theme::panelLight);
        b->onClick = [this, cat]
        {
            currentCategory = cat;
            for (auto* other : categoryButtons)
                other->setToggleState (other->getButtonText() == cat, dontSendNotification);
            applyFilter();
        };
        categoryHolder.addAndMakeVisible (b);
    }

    resized();
}

void LoopBrowser::applyFilter()
{
    filtered.clear();
    const auto text = search.getText().trim();

    for (auto& l : all)
    {
        if (currentCategory != "Tout" && l.category != currentCategory)
            continue;
        if (text.isNotEmpty() && ! l.name.containsIgnoreCase (text) && ! l.category.containsIgnoreCase (text))
            continue;
        filtered.push_back (l);
    }

    if (previewRow >= 0)
    {
        ctx.engine.stopPreview();
        previewRow = -1;
    }

    list.updateContent();
    list.repaint();

    if (ctx.loops.isScanning())
        status.setText ("Analyse de la bibliothèque…"_u, dontSendNotification);
    else
        status.setText (String ((int) filtered.size()) + " boucle(s) — glissez-les sur une piste"_u, dontSendNotification);
}

void LoopBrowser::paint (Graphics& g)
{
    g.fillAll (Theme::panel);
    g.setColour (Colours::black);
    g.fillRect (0, 0, 1, getHeight());
}

void LoopBrowser::resized()
{
    auto r = getLocalBounds().reduced (10, 8).withTrimmedLeft (1);
    title.setBounds (r.removeFromTop (28));
    r.removeFromTop (4);
    search.setBounds (r.removeFromTop (30));
    r.removeFromTop (8);

    // catégories en grille de 3 colonnes
    const int cols = 3, h = 28, gap = 4;
    const int rows = ((int) categoryButtons.size() + cols - 1) / cols;
    auto catArea = r.removeFromTop (rows * (h + gap));
    categoryHolder.setBounds (catArea);
    const int w = (catArea.getWidth() - (cols - 1) * gap) / cols;
    for (int i = 0; i < categoryButtons.size(); ++i)
        categoryButtons[i]->setBounds ((i % cols) * (w + gap), (i / cols) * (h + gap), w, h);

    r.removeFromTop (6);
    auto bottom = r.removeFromBottom (30);
    foldersButton.setBounds (bottom.removeFromRight (100));
    status.setBounds (bottom);
    r.removeFromBottom (6);
    list.setBounds (r);
}

int LoopBrowser::getNumRows()
{
    return (int) filtered.size();
}

void LoopBrowser::paintListBoxItem (int row, Graphics& g, int width, int height, bool selected)
{
    if (row < 0 || row >= (int) filtered.size())
        return;

    auto& l = filtered[(size_t) row];
    auto r = Rectangle<int> (0, 0, width, height);

    if (selected)
    {
        g.setColour (Theme::panelLight);
        g.fillRect (r);
    }

    const auto colour = l.isMidi ? Colour (0xff4cc35a) : Colour (0xff2f8fe8);
    auto icon = r.removeFromLeft (height).reduced (6).toFloat();
    g.setColour (colour);
    g.fillRoundedRectangle (icon, 6.0f);

    Path p = row == previewRow ? Icons::stop() : (l.isMidi ? Icons::pianoRoll() : Icons::waveform());
    g.setColour (Colours::white);
    g.fillPath (p, p.getTransformToScaleToFit (icon.reduced (7), true));

    g.setColour (Theme::text);
    g.setFont (Theme::font (14.0f));
    auto bpmArea = r.removeFromRight (64);
    g.drawText (l.name, r.reduced (6, 0).withTrimmedBottom (12), Justification::bottomLeft, true);
    g.setColour (Theme::textDim);
    g.setFont (Theme::font (11.0f));
    g.drawText (l.category, r.reduced (6, 0).withTrimmedTop (height - 15), Justification::topLeft, true);
    g.drawText (l.bpm > 0 ? String (roundToInt (l.bpm)) + " BPM" : String ("—"_u), bpmArea.reduced (6, 0),
                Justification::centredRight);

    g.setColour (Colours::black.withAlpha (0.3f));
    g.fillRect (0, height - 1, width, 1);
}

void LoopBrowser::listBoxItemClicked (int row, const MouseEvent&)
{
    togglePreview (row);
}

void LoopBrowser::togglePreview (int row)
{
    if (row == previewRow || row < 0 || row >= (int) filtered.size())
    {
        ctx.engine.stopPreview();
        previewRow = -1;
        list.repaint();
        return;
    }

    auto& l = filtered[(size_t) row];
    previewRow = row;

    if (l.isMidi)
    {
        std::vector<NoteData> notes;
        double length = 4;
        if (LoopLibrary::readMidiLoop (l.file, notes, length))
            ctx.engine.startPreviewMidi (notes, length, Project::presetForCategory (l.category + " " + l.name));
    }
    else
    {
        ctx.engine.startPreviewAudio (l.file, l.bpm);
    }

    list.repaint();
}

var LoopBrowser::getDragSourceDescription (const SparseSet<int>& rows)
{
    if (rows.isEmpty() || rows[0] >= (int) filtered.size())
        return {};

    auto& l = filtered[(size_t) rows[0]];
    return StringArray { "myband-loop", l.file.getFullPathName(), String (l.bpm), l.category, l.isMidi ? "1" : "0" }
               .joinIntoString ("\n");
}

void LoopBrowser::showFoldersMenu()
{
    PopupMenu m;
    auto folders = ctx.loops.getFolders();

    // Android : pas d'accès direct aux dossiers ; la bibliothèque est celle de l'application
    m.addItem (1, "Ajouter un dossier de boucles…"_u, ! Platform::isMobile);

   #if JUCE_MAC
    File appleLoops ("/Library/Audio/Apple Loops");
    m.addItem (2, "Ajouter les Apple Loops installées"_u, appleLoops.isDirectory() && ! folders.contains (appleLoops));
   #endif

    m.addItem (3, "Analyser à nouveau"_u);
    if (! Platform::isMobile)
        m.addItem (4, "Ouvrir le dossier de boucles MyBand");

    if (! folders.isEmpty())
    {
        PopupMenu remove;
        for (int i = 0; i < folders.size(); ++i)
            remove.addItem (100 + i, folders[i].getFullPathName());
        m.addSubMenu ("Retirer un dossier", remove);
    }

    m.showMenuAsync (PopupMenu::Options().withTargetComponent (&foldersButton), [this, folders] (int r)
    {
        if (r == 1)
        {
            auto chooser = std::make_shared<FileChooser> ("Dossier de boucles", File::getSpecialLocation (File::userMusicDirectory));
            chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectDirectories,
                                  [this, chooser] (const FileChooser& fc)
            {
                if (fc.getResult().isDirectory())
                    ctx.loops.addFolder (fc.getResult());
            });
        }
       #if JUCE_MAC
        else if (r == 2) ctx.loops.addFolder (File ("/Library/Audio/Apple Loops"));
       #endif
        else if (r == 3) ctx.loops.rescan();
        else if (r == 4)
        {
            LoopLibrary::getDefaultFolder().createDirectory();
            LoopLibrary::getDefaultFolder().revealToUser();
        }
        else if (r >= 100 && r - 100 < folders.size())
            ctx.loops.removeFolder (folders[r - 100]);

        status.setText ("Analyse de la bibliothèque…"_u, dontSendNotification);
    });
}
