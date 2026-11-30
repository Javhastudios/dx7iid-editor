#include "PluginEditor.h"
#include "BinaryData.h"

namespace
{
juce::String resourceText (const char* name)
{
    int size = 0;
    if (const auto* data = BinaryData::getNamedResource (name, size))
        return juce::String::fromUTF8 (data, size);
    return {};
}

// El script se pasa al navegador como texto ASCII: los caracteres no ASCII (acentos, flechas) se
// escriben como \uXXXX, que JavaScript entiende igual en cadenas y que en comentarios no importa.
// (En Linux, JUCE 8.0.10 mide mal los mensajes con caracteres de varios bytes.)
juce::String asciiScript (const juce::String& src)
{
    juce::String out;
    out.preallocateBytes ((size_t) src.length() + 64);
    for (auto p = src.getCharPointer(); ! p.isEmpty();)
    {
        const auto c = p.getAndAdvance();
        if (c < 128)
            out += juce::String::charToString (c);
        else
            out += "\\u" + juce::String::toHexString ((int) c).paddedLeft ('0', 4);
    }
    return out;
}

juce::File defaultFolder()
{
    auto dir = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("DX7IID Editor");
    dir.createDirectory();
    return dir;
}
} // namespace

//==============================================================================
bool Dx7AudioProcessorEditor::Browser::pageAboutToLoad (const juce::String& url)
{
    // Solo el propio editor. Cualquier enlace externo se abre en el navegador del sistema.
    if (url.startsWith (getResourceProviderRoot()) || url.startsWith ("about:")
        || url.startsWith ("data:") || url.startsWith ("blob:"))
        return true;

    if (url.startsWith ("http://") || url.startsWith ("https://"))
        juce::URL (url).launchInDefaultBrowser();
    return false;
}

void Dx7AudioProcessorEditor::Browser::newWindowAttemptingToLoad (const juce::String& url)
{
    if (url.startsWith ("http://") || url.startsWith ("https://"))
        juce::URL (url).launchInDefaultBrowser();
}

//==============================================================================
Dx7AudioProcessorEditor::Dx7AudioProcessorEditor (Dx7AudioProcessor& p)
    : AudioProcessorEditor (p), processor (p)
{
    browser = std::make_unique<Browser> (makeOptions());
    addAndMakeVisible (*browser);

    setResizable (true, true);
    setResizeLimits (900, 560, 2400, 1600);
    setSize (1240, 880);

    browser->goToURL (juce::WebBrowserComponent::getResourceProviderRoot());
    startTimerHz (30);
}

Dx7AudioProcessorEditor::~Dx7AudioProcessorEditor()
{
    stopTimer();
    browser.reset();
    processor.closeAllInputs();
}

void Dx7AudioProcessorEditor::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colours::black);
}

void Dx7AudioProcessorEditor::resized()
{
    if (browser != nullptr)
        browser->setBounds (getLocalBounds());
}

juce::WebBrowserComponent::Options Dx7AudioProcessorEditor::makeOptions()
{
    using Options = juce::WebBrowserComponent::Options;

    return Options {}
        .withNativeIntegrationEnabled()
        .withKeepPageLoadedWhenBrowserIsHidden()
        .withUserScript (asciiScript (resourceText ("bridge_js")))
        .withResourceProvider ([this] (const juce::String& path) { return provide (path); })
        .withEventListener ("dx7.ready", [this] (const juce::var&)
        {
            emit ("dx7.init", processor.getInitPayload());
            ready = true;
        })
        .withEventListener ("dx7.midiOut", [this] (const juce::var& v)
        {
            std::vector<uint8_t> bytes;
            if (auto* arr = v.getProperty ("bytes", {}).getArray())
                for (const auto& b : *arr)
                    bytes.push_back ((uint8_t) ((int) b & 0xFF));
            processor.handleMidiOutFromUI (v.getProperty ("id", "").toString(), bytes);
        })
        .withEventListener ("dx7.config", [this] (const juce::var& v) { processor.handleConfig (v); })
        .withEventListener ("dx7.openInput", [this] (const juce::var& v)
        {
            processor.handleOpenInput (v.getProperty ("id", "").toString(), (bool) v.getProperty ("open", false));
        })
        .withEventListener ("dx7.state", [this] (const juce::var& v) { processor.handleState (v.getProperty ("json", "").toString()); })
        .withEventListener ("dx7.snapshot", [this] (const juce::var& v)
        {
            processor.handleSnapshot (v.getProperty ("values", {}), v.getProperty ("name", "").toString());
        })
        .withEventListener ("dx7.options", [this] (const juce::var& v) { processor.handleOptions (v); })
        .withEventListener ("dx7.openFile", [this] (const juce::var& v) { openFile (v); })
        .withEventListener ("dx7.saveFile", [this] (const juce::var& v) { saveFile (v); })
        .withEventListener ("dx7.openUrl", [] (const juce::var& v)
        {
            const auto url = v.getProperty ("url", "").toString();
            if (url.startsWith ("http://") || url.startsWith ("https://"))
                juce::URL (url).launchInDefaultBrowser();
        });
}

std::optional<juce::WebBrowserComponent::Resource> Dx7AudioProcessorEditor::provide (const juce::String& path)
{
    if (path == "/" || path == "/index.html")
    {
        int size = 0;
        if (const auto* data = BinaryData::getNamedResource ("dx7iideditor_html", size))
        {
            juce::WebBrowserComponent::Resource r;
            r.data.resize ((size_t) size);
            std::memcpy (r.data.data(), data, (size_t) size);
            r.mimeType = "text/html";
            return r;
        }
    }
    return std::nullopt;
}

void Dx7AudioProcessorEditor::emit (const char* id, const juce::var& payload)
{
    if (browser != nullptr)
        browser->emitEventIfBrowserIsVisible (id, payload);
}

void Dx7AudioProcessorEditor::timerCallback()
{
    if (! ready)
        return;

    std::vector<Dx7AudioProcessor::Incoming> in;
    processor.takeIncoming (in);
    if (! in.empty())
    {
        juce::Array<juce::var> list;
        for (const auto& m : in)
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("id", m.port);
            juce::Array<juce::var> bytes;
            for (auto b : m.bytes)
                bytes.add ((int) b);
            o->setProperty ("bytes", bytes);
            list.add (juce::var (o));
        }
        auto* o = new juce::DynamicObject();
        o->setProperty ("list", list);
        emit ("dx7.midiIn", juce::var (o));
    }

    if (browser != nullptr && browser->isVisible())
    {
        auto dirty = processor.collectDirtyParams();
        if (! dirty.isEmpty())
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("list", dirty);
            emit ("dx7.params", juce::var (o));
        }
    }

    const auto status = processor.takeStatus();
    if (status.isNotEmpty())
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("msg", status);
        emit ("dx7.status", juce::var (o));
    }
}

//============================================================================== archivos
void Dx7AudioProcessorEditor::openFile (const juce::var& req)
{
    const auto reqId = (int) req.getProperty ("reqId", 0);
    auto accept = req.getProperty ("accept", "").toString(); // ".syx" o ".json"
    juce::String pattern = "*";
    if (accept.isNotEmpty())
    {
        juce::StringArray exts;
        exts.addTokens (accept, ",", "");
        exts.trim();
        for (auto& e : exts)
            e = "*" + e;
        pattern = exts.joinIntoString (";");
    }

    chooser = std::make_unique<juce::FileChooser> ("Abrir", defaultFolder(), pattern);
    juce::Component::SafePointer<Dx7AudioProcessorEditor> safe (this);

    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [safe, reqId] (const juce::FileChooser& fc)
                          {
                              if (safe == nullptr)
                                  return;
                              auto* o = new juce::DynamicObject();
                              o->setProperty ("reqId", reqId);
                              const auto f = fc.getResult();
                              juce::MemoryBlock mb;
                              if (f.existsAsFile() && f.getSize() < 4 * 1024 * 1024 && f.loadFileAsData (mb))
                              {
                                  juce::Array<juce::var> bytes;
                                  bytes.ensureStorageAllocated ((int) mb.getSize());
                                  for (size_t i = 0; i < mb.getSize(); ++i)
                                      bytes.add ((int) static_cast<const uint8_t*> (mb.getData())[i]);
                                  o->setProperty ("name", f.getFileName());
                                  o->setProperty ("bytes", bytes);
                              }
                              safe->emit ("dx7.fileOpened", juce::var (o));
                          });
}

void Dx7AudioProcessorEditor::saveFile (const juce::var& req)
{
    auto name = juce::File::createLegalFileName (req.getProperty ("name", "dx7iid.syx").toString());
    juce::MemoryBlock mb;
    if (auto* arr = req.getProperty ("bytes", {}).getArray())
        for (const auto& b : *arr)
        {
            const auto byte = (uint8_t) ((int) b & 0xFF);
            mb.append (&byte, 1);
        }

    const auto ext = juce::File (name).getFileExtension();
    chooser = std::make_unique<juce::FileChooser> ("Guardar", defaultFolder().getChildFile (name),
                                                   ext.isNotEmpty() ? "*" + ext : "*");
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                              | juce::FileBrowserComponent::warnAboutOverwriting,
                          [mb] (const juce::FileChooser& fc)
                          {
                              const auto f = fc.getResult();
                              if (f != juce::File())
                                  f.replaceWithData (mb.getData(), mb.getSize());
                          });
}
