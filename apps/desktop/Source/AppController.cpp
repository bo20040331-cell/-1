// SPDX-License-Identifier: AGPL-3.0-only
#include "AppController.h"

#include "aurora/core/BuildInfo.h"
#include "aurora/project/ProjectCommands.h"
#include "aurora/project/ProjectFile.h"

namespace aurora::desktop
{

using project::ProjectFile::pathFromUtf8;
using project::ProjectFile::pathToUtf8;

std::filesystem::path toPath (const juce::File& f)  { return pathFromUtf8 (f.getFullPathName().toStdString()); }
juce::File toFile (const std::filesystem::path& p)  { return juce::File (juce::String::fromUTF8 (pathToUtf8 (p).c_str())); }

namespace
{
    Workspace workspaceForCommand (juce::CommandID id)
    {
        switch (id)
        {
            case AppController::showCompose:  return Workspace::compose;
            case AppController::showMix:      return Workspace::mix;
            case AppController::showAIStudio: return Workspace::aiStudio;
            default:                          return Workspace::arrange;
        }
    }

    juce::String projectLabel (const project::ProjectDocument& doc)
    {
        return juce::String::fromUTF8 (doc.getSettings().name.c_str());
    }
}

//==============================================================================
AppController::AppController (project::ProjectDocument& doc, MainComponent& mainView)
    : document (doc), view (mainView)
{
    auto& transport = view.getTransportBar();
    transport.onPlayStopClicked = [this] { togglePlayStop(); };
    transport.onTempoEdited = [this] (const juce::String& text) { setTempoFromText (text); };

    view.getWorkspaces().onWorkspaceChanged = [this] (Workspace w)
    {
        view.showStatusMessage (getWorkspaceName (w) + " workspace");
    };

    document.addListener ([this] { refreshViews(); });

    commandManager.registerAllCommandsForTarget (this);
    commandManager.registerAllCommandsForTarget (juce::JUCEApplication::getInstance());   // Quit
    commandManager.setFirstCommandTarget (this);
    view.addKeyListener (commandManager.getKeyMappings());

    refreshViews();
    view.showStatusMessage ("Ready");
}

AppController::~AppController()
{
    view.removeKeyListener (commandManager.getKeyMappings());
    commandManager.setFirstCommandTarget (nullptr);
}

juce::String AppController::getWindowTitle() const
{
    return projectLabel (document) + (document.hasUnsavedChanges() ? " *" : "")
         + " - " + juce::String (core::makeWindowTitle (core::getBuildInfo()));
}

void AppController::refreshViews()
{
    const auto& s = document.getSettings();
    auto& transport = view.getTransportBar();
    transport.setTempoText (project::formatTempo (s.tempoBpm));
    transport.setTimeSignatureText (project::formatTimeSignature (s.timeSignature));
    transport.setPlaying (playing);

    commandManager.commandStatusChanged();   // refresh Undo/Redo text and enablement
    menuItemsChanged();

    if (onTitleChanged)
        onTitleChanged (getWindowTitle());
}

//==============================================================================
void AppController::setTempoFromText (const juce::String& text)
{
    const auto trimmed = text.trim();
    const bool numeric = trimmed.isNotEmpty()
                      && trimmed.containsOnly ("0123456789.")
                      && trimmed.indexOfChar ('.') == trimmed.lastIndexOfChar ('.');

    // Entering the tempo that is already set (e.g. "120.0" for 120) changes
    // nothing, so it must not create an undo step or mark the project as changed.
    if (numeric && juce::exactlyEqual (trimmed.getDoubleValue(), document.getSettings().tempoBpm))
    {
        refreshViews();
        return;
    }

    core::Result result = numeric
        ? document.execute (std::make_unique<project::SetTempoCommand> (document.getSettingsForCommands(),
                                                                        trimmed.getDoubleValue()))
        : core::Result::fail ("Tempo must be a number");

    if (result.failed())
        view.showStatusMessage (juce::String::fromUTF8 (result.getError().c_str()), true);

    refreshViews();   // shows the current tempo again if the edit was rejected
}

void AppController::togglePlayStop()
{
    playing = ! playing;
    refreshViews();
    view.showStatusMessage (playing ? "Playing (audio playback is connected in M1)" : "Stopped");
}

//==============================================================================
void AppController::confirmDiscardChanges (std::function<void()> proceed)
{
    if (! document.hasUnsavedChanges())
    {
        proceed();
        return;
    }

    auto callback = [this, proceed = std::move (proceed)] (int result)
    {
        if (result == 1)        // Yes: save first
            saveProjectThen (proceed);
        else if (result == 2)   // No: discard
            proceed();
        // 0: Cancel
    };

    juce::NativeMessageBox::showYesNoCancelBox (juce::MessageBoxIconType::QuestionIcon,
                                                "Unsaved changes",
                                                "Save changes to \"" + projectLabel (document) + "\" first?",
                                                &view,
                                                juce::ModalCallbackFunction::create (std::move (callback)));
}

void AppController::createNewProject()
{
    confirmDiscardChanges ([this]
    {
        playing = false;
        document.createNew();
        view.showStatusMessage ("New project");
    });
}

void AppController::openProjectWithChooser()
{
    confirmDiscardChanges ([this]
    {
        fileChooser = std::make_unique<juce::FileChooser> ("Open AURORA project (choose the .aurora folder)",
                                                           juce::File::getSpecialLocation (juce::File::userDocumentsDirectory));

        fileChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                                  [this] (const juce::FileChooser& chooser)
        {
            const auto folder = chooser.getResult();
            if (folder == juce::File())
                return;   // cancelled

            const auto result = document.open (toPath (folder));
            if (result.wasOk())
            {
                playing = false;   // a newly opened project starts stopped
                refreshViews();
            }
            reportResult (result, "Opened " + folder.getFileName());
        });
    });
}

void AppController::saveProjectThen (std::function<void()> afterSave)
{
    if (! document.hasFile())
    {
        saveProjectAsThen (std::move (afterSave));
        return;
    }

    const auto result = document.save();
    reportResult (result, "Saved");

    if (result.wasOk() && afterSave)
        afterSave();
}

void AppController::saveProjectAsThen (std::function<void()> afterSave)
{
    const auto suggested = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                               .getChildFile (juce::File::createLegalFileName (projectLabel (document)) + ".aurora");

    fileChooser = std::make_unique<juce::FileChooser> ("Save AURORA project as", suggested);

    fileChooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                                  | juce::FileBrowserComponent::warnAboutOverwriting,
                              [this, afterSave = std::move (afterSave)] (const juce::FileChooser& chooser)
    {
        const auto target = chooser.getResult();
        if (target == juce::File())
            return;   // cancelled

        auto doSave = [this, target, afterSave]
        {
            const auto result = document.saveAs (toPath (target));
            reportResult (result, "Saved as " + (document.hasFile() ? toFile (*document.getFolder()).getFileName() : juce::String()));

            if (result.wasOk() && afterSave)
                afterSave();
        };

        // The dialog only warns about overwriting files, but a project is a
        // folder: ask before replacing another existing project.
        const auto projectFolder = toFile (project::ProjectFile::withFolderExtension (toPath (target)));
        const bool isCurrentProject = document.hasFile() && toFile (*document.getFolder()) == projectFolder;

        if (! isCurrentProject && projectFolder.getChildFile ("project.json").existsAsFile())
        {
            juce::NativeMessageBox::showOkCancelBox (juce::MessageBoxIconType::WarningIcon,
                                                     "Replace project?",
                                                     "\"" + projectFolder.getFileName() + "\" already exists. Replace it?",
                                                     &view,
                                                     juce::ModalCallbackFunction::create ([doSave] (int ok) { if (ok != 0) doSave(); }));
            return;
        }

        doSave();
    });
}

void AppController::reportResult (const core::Result& result, const juce::String& successMessage)
{
    if (result.wasOk())
    {
        view.showStatusMessage (successMessage);
        return;
    }

    const auto message = juce::String::fromUTF8 (result.getError().c_str());
    view.showStatusMessage (message, true);
    juce::NativeMessageBox::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "AURORA", message, &view);
}

//==============================================================================
void AppController::getAllCommands (juce::Array<juce::CommandID>& commands)
{
    commands.addArray ({ newProject, openProject, saveProject, saveProjectAs, undo, redo, playStop,
                         showArrange, showCompose, showMix, showAIStudio });
}

void AppController::getCommandInfo (juce::CommandID id, juce::ApplicationCommandInfo& info)
{
    const auto cmd = juce::ModifierKeys::commandModifier;
    const auto& bus = document.getCommandBus();

    switch (id)
    {
        case newProject:
            info.setInfo ("New Project", "Start a new, empty project", "File", 0);
            info.addDefaultKeypress ('n', cmd);
            break;
        case openProject:
            info.setInfo ("Open Project...", "Open an .aurora project folder", "File", 0);
            info.addDefaultKeypress ('o', cmd);
            break;
        case saveProject:
            info.setInfo ("Save", "Save the project", "File", 0);
            info.addDefaultKeypress ('s', cmd);
            break;
        case saveProjectAs:
            info.setInfo ("Save As...", "Save the project to a new folder", "File", 0);
            info.addDefaultKeypress ('s', cmd | juce::ModifierKeys::shiftModifier);
            break;
        case undo:
        {
            const auto what = juce::String::fromUTF8 (bus.getUndoDescription().c_str());
            info.setInfo (what.isEmpty() ? "Undo" : "Undo " + what, "Undo the last change", "Edit", 0);
            info.setActive (bus.canUndo());
            info.addDefaultKeypress ('z', cmd);
            break;
        }
        case redo:
        {
            const auto what = juce::String::fromUTF8 (bus.getRedoDescription().c_str());
            info.setInfo (what.isEmpty() ? "Redo" : "Redo " + what, "Redo the last undone change", "Edit", 0);
            info.setActive (bus.canRedo());
            info.addDefaultKeypress ('y', cmd);
            info.addDefaultKeypress ('z', cmd | juce::ModifierKeys::shiftModifier);
            break;
        }
        case playStop:
            info.setInfo (playing ? "Stop" : "Play", "Start or stop the transport", "Transport", 0);
            info.addDefaultKeypress (juce::KeyPress::spaceKey, 0);
            break;
        case showArrange:
        case showCompose:
        case showMix:
        case showAIStudio:
        {
            const auto w = workspaceForCommand (id);
            info.setInfo (getWorkspaceName (w), "Show the " + getWorkspaceName (w) + " workspace", "View", 0);
            info.setTicked (view.getWorkspaces().getCurrentWorkspace() == w);
            info.addDefaultKeypress ('1' + (int) w, cmd);
            break;
        }
        default:
            break;
    }
}

bool AppController::perform (const InvocationInfo& info)
{
    switch (info.commandID)
    {
        case newProject:    createNewProject(); return true;
        case openProject:   openProjectWithChooser(); return true;
        case saveProject:   saveProjectThen ({}); return true;
        case saveProjectAs: saveProjectAsThen ({}); return true;

        case undo:
        {
            const auto what = juce::String::fromUTF8 (document.getCommandBus().getUndoDescription().c_str());
            const auto r = document.getCommandBus().undo();
            reportResult (r, "Undid " + what);
            return true;
        }
        case redo:
        {
            const auto what = juce::String::fromUTF8 (document.getCommandBus().getRedoDescription().c_str());
            const auto r = document.getCommandBus().redo();
            reportResult (r, "Redid " + what);
            return true;
        }

        case playStop:      togglePlayStop(); return true;

        case showArrange:
        case showCompose:
        case showMix:
        case showAIStudio:
            view.getWorkspaces().showWorkspace (workspaceForCommand (info.commandID));
            commandManager.commandStatusChanged();
            return true;

        default:
            return false;
    }
}

//==============================================================================
juce::StringArray AppController::getMenuBarNames()
{
    return { "File", "Edit", "View", "Transport" };
}

juce::PopupMenu AppController::getMenuForIndex (int index, const juce::String&)
{
    juce::PopupMenu menu;

    switch (index)
    {
        case 0:
            menu.addCommandItem (&commandManager, newProject);
            menu.addCommandItem (&commandManager, openProject);
            menu.addSeparator();
            menu.addCommandItem (&commandManager, saveProject);
            menu.addCommandItem (&commandManager, saveProjectAs);
           #if ! JUCE_MAC
            menu.addSeparator();
            menu.addCommandItem (&commandManager, juce::StandardApplicationCommandIDs::quit);
           #endif
            break;
        case 1:
            menu.addCommandItem (&commandManager, undo);
            menu.addCommandItem (&commandManager, redo);
            break;
        case 2:
            for (auto id : { showArrange, showCompose, showMix, showAIStudio })
                menu.addCommandItem (&commandManager, id);
            break;
        case 3:
            menu.addCommandItem (&commandManager, playStop);
            break;
        default:
            break;
    }

    return menu;
}

} // namespace aurora::desktop
