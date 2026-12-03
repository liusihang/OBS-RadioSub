// SPDX-License-Identifier: GPL-3.0-only
#include <obs-module.h>
#include <obs-hotkey.h>
#include <media-io/audio-resampler.h>
#include <util/platform.h>
#include <callback/proc.h>
#include <QByteArray>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QtEndian>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>
#include "audio.hpp"
#include "caption.hpp"
#include "database.hpp"

namespace radiosub {
constexpr auto sourceId = "radiosub_caption_source";
constexpr uint32_t magic = 0x52534156;
enum class Frame : uint32_t { Config=1, Reset=2, Audio=3, Quit=4, Gap=5 };
int64_t clockUs() { return int64_t(os_gettime_ns()/1000); }

QString moduleFile(const char *file)
{
    char *path=obs_module_file(file);
    const auto result=QString::fromUtf8(path ? path : "");
    bfree(path);
    return result;
}

struct Settings {
    QString input, database, language, worker, config;
    int offset=0;
    bool enabled=true;
    bool restartNeeded(const Settings &other) const
    {
        return input!=other.input || database!=other.database || language!=other.language ||
               worker!=other.worker || config!=other.config || enabled!=other.enabled;
    }
    bool traditional() const { return language=="zh-TW" || (language=="auto" && QString::fromUtf8(obs_get_locale())=="zh-TW"); }
};

class CaptionSource {
    obs_source_t *self_;
    std::atomic<bool> stop_{false};
    std::mutex settingsMutex_, captionMutex_;
    std::condition_variable changed_;
    Settings settings_;
    Appearance appearance_;
    Caption caption_;
    AudioQueue queue_;
    std::atomic<uint64_t> resetRequest_{0}, epoch_{1};
    std::atomic<uint64_t> droppedBlocks_{0};
    std::thread thread_;
    obs_hotkey_id hotkey_=OBS_INVALID_HOTKEY_ID;
    QImage image_;
    QString presentation_;
    gs_texture_t *texture_=nullptr;
    bool upload_=false;
    std::atomic<uint32_t> width_{1920}, height_{1080};

    Settings settings()
    {
        std::lock_guard lock(settingsMutex_);
        return settings_;
    }
    void status(const QString &state, const QString &message={})
    {
        std::lock_guard lock(captionMutex_);
        caption_={}; caption_.state=state; caption_.message=message;
    }
    static void audio(void *data, obs_source_t *source, const audio_data *audio, bool muted)
    {
        auto &s=*static_cast<CaptionSource *>(data);
        obs_audio_info info{};
        if (s.stop_.load() || !audio->frames || !obs_get_audio_info(&info)) return;
        const float *planes[MAX_AV_PLANES]{};
        const auto channels=uint32_t(get_audio_channels(info.speakers));
        for (uint32_t i=0;i<channels && i<MAX_AV_PLANES;++i) planes[i]=reinterpret_cast<const float *>(audio->data[i]);
        if (!s.queue_.push(planes,audio->frames,info.samples_per_sec,channels,int(info.speakers),
                           int64_t(audio->timestamp),int64_t(os_gettime_ns()),obs_source_get_sync_offset(source),muted)) {
            ++s.droppedBlocks_; ++s.resetRequest_;
        }
    }
    static void mediaReset(void *data, calldata_t *)
    {
        auto &s=*static_cast<CaptionSource *>(data);
        s.queue_.reset(); ++s.resetRequest_;
    }
    static void toggle(void *data, obs_hotkey_id, obs_hotkey_t *, bool pressed)
    {
        if (!pressed) return;
        auto &s=*static_cast<CaptionSource *>(data);
        obs_data_t *values=obs_source_get_settings(s.self_);
        obs_data_set_bool(values,"enabled",!obs_data_get_bool(values,"enabled"));
        obs_source_update(s.self_,values);
        obs_data_release(values);
    }
    static void getStatus(void *data, calldata_t *result)
    {
        auto &s=*static_cast<CaptionSource *>(data);
        const auto c=s.snapshot();
        const QJsonObject object{{"state",c.state},{"message",c.message},{"audio_id",c.audioId},
            {"source_text",c.source},{"translated_text",c.translation},{"source_kind",c.kind},
            {"valid_until_us",double(c.untilUs)},{"epoch",double(c.epoch)},
            {"stream_epoch",double(s.epoch_.load())},{"dropped_blocks",double(s.droppedBlocks_.load())}};
        const auto json=QJsonDocument(object).toJson(QJsonDocument::Compact);
        calldata_set_string(result,"json",json.constData());
    }
    static bool send(QProcess &process, Frame kind, uint64_t epoch, int64_t stamp=0, const QByteArray &payload={})
    {
        QByteArray bytes(32, char(0));
        qToLittleEndian<uint32_t>(magic,bytes.data());
        qToLittleEndian<uint32_t>(uint32_t(kind),bytes.data()+4);
        qToLittleEndian<uint64_t>(epoch,bytes.data()+8);
        qToLittleEndian<int64_t>(stamp,bytes.data()+16);
        qToLittleEndian<uint32_t>(uint32_t(payload.size()),bytes.data()+24);
        bytes.append(payload);
        return process.write(bytes)==bytes.size();
    }
    static QByteArray configuration(int offset, bool first=false)
    {
        QJsonObject json{{"offset_ms",offset}};
        if (first) json.insert("host_clock_us",double(clockUs()));
        return QJsonDocument(json).toJson(QJsonDocument::Compact);
    }
    bool events(QProcess &process, QByteArray &pending, bool &ready, int64_t &outstanding)
    {
        pending+=process.readAllStandardOutput();
        if (pending.size()>1'048'576) return false;
        qsizetype end=0;
        while ((end=pending.indexOf('\n'))>=0) {
            const auto raw=pending.left(end); pending.remove(0,end+1);
            QJsonParseError error{};
            const auto document=QJsonDocument::fromJson(raw,&error);
            if (error.error!=QJsonParseError::NoError || !document.isObject()) return false;
            const auto event=document.object();
            const auto name=event.value("event").toString();
            if (name=="ready") ready=true;
            else if (name=="credit") outstanding=std::max<int64_t>(0,outstanding-int64_t(event.value("bytes").toDouble()));
            else if (name=="error") { status("ERROR",event.value("message").toString()); return false; }
            else if (name=="caption") {
                const auto eventEpoch=uint64_t(event.value("epoch").toDouble());
                std::lock_guard lock(captionMutex_);
                if (eventEpoch!=epoch_.load()) continue;
                caption_.source=event.value("source").toString();
                caption_.translation=event.value("translation").toString();
                caption_.kind=event.value("source_kind").toString();
                caption_.audioId=event.value("audio_id").toString();
                caption_.state=event.value("state").toString("SEARCHING");
                caption_.message.clear();
                caption_.untilUs=int64_t(event.value("valid_until_us").toDouble());
                caption_.epoch=eventEpoch;
            }
        }
        const auto error=process.readAllStandardError();
        if (!error.isEmpty()) blog(LOG_DEBUG,"[OBS RadioSub] worker: %s",error.left(4096).constData());
        return true;
    }
    void session(const Settings &initial, obs_source_t *target, const QString &database)
    {
        QProcess process;
        auto environment=QProcessEnvironment::systemEnvironment();
        environment.remove("PYTHONHOME"); environment.remove("PYTHONPATH");
        environment.insert("GAMESUB_OBS_PORT","0");
        environment.insert("OMP_NUM_THREADS","1"); environment.insert("OPENBLAS_NUM_THREADS","1");
        process.setProcessEnvironment(environment);
        process.setProgram(initial.worker);
        process.setArguments({"--db",database,"--config",initial.config,
                              "--language",initial.traditional() ? "zh-TW" : "zh-CN"});
        process.setProcessChannelMode(QProcess::SeparateChannels);
        process.start();
        if (!process.waitForStarted(5000)) { status("ERROR",process.errorString()); return; }
        status("STARTING",QString::fromUtf8("正在加载字幕库：")+QFileInfo(database).fileName());
        blog(LOG_INFO,"[OBS RadioSub] library=%s input=%s",database.toUtf8().constData(),obs_source_get_name(target));
        QByteArray pending;
        int64_t outstanding=0;
        bool ready=false, attached=false;
        const auto started=clockUs();
        while (!ready && !stop_.load() && !initial.restartNeeded(settings()) && clockUs()-started<90'000'000) {
            process.waitForReadyRead(25);
            if (!events(process,pending,ready,outstanding) || process.state()==QProcess::NotRunning) break;
        }
        std::unique_ptr<audio_resampler_t,decltype(&audio_resampler_destroy)> resampler(nullptr,audio_resampler_destroy);
        SourceClock sourceClock;
        uint32_t inputRate=0; int speakers=0;
        uint64_t generation=0, reset=resetRequest_.load();
        int offset=initial.offset;
        bool wasMuted=false;
        auto resetStream=[&] {
            ++epoch_; resampler.reset(); sourceClock={}; generation=0;
            status("SEARCHING");
            return send(process,Frame::Reset,epoch_.load()) && send(process,Frame::Config,epoch_.load(),0,configuration(offset));
        };
        if (ready && !stop_.load() && !initial.restartNeeded(settings())) {
            queue_.reset(); ++epoch_;
            send(process,Frame::Reset,epoch_.load());
            send(process,Frame::Config,epoch_.load(),0,configuration(offset,true));
            const auto signal=obs_source_get_signal_handler(target);
            for (auto name : {"media_pause","media_stopped","media_ended","media_restart"})
                signal_handler_connect(signal,name,mediaReset,this);
            obs_source_add_audio_capture_callback(target,audio,this);
            attached=true; status("SEARCHING");
            while (!stop_.load() && !initial.restartNeeded(settings()) && !obs_source_removed(target)) {
                const auto current=settings();
                if (current.offset!=offset) {
                    offset=current.offset; status("SEARCHING");
                    if (!resetStream()) break;
                }
                if (reset!=resetRequest_.load()) {
                    reset=resetRequest_.load(); queue_.reset();
                    if (!resetStream()) break;
                }
                process.waitForReadyRead(5);
                if (!events(process,pending,ready,outstanding) || process.state()==QProcess::NotRunning) break;
                // A muted/disabled source can stop sending PCM altogether.
                // Clear its held cue without waiting for another audio packet.
                if (obs_source_muted(target) || !obs_source_enabled(target)) {
                    if (!wasMuted) { queue_.reset(); resetStream(); wasMuted=true; }
                    AudioBlock ignored;
                    for (int count=0;count<64 && queue_.pop(ignored);++count) {}
                    status("MUTED");
                    continue;
                }
                AudioBlock block;
                // Bound every pass so process stderr/control events stay serviced.
                for (int count=0;count<8 && queue_.pop(block);++count) {
                    if (block.muted) {
                        if (!wasMuted) { queue_.reset(); resetStream(); status("MUTED"); }
                        wasMuted=true; continue;
                    }
                    if (wasMuted) { resetStream(); wasMuted=false; }
                    if ((generation && generation!=block.generation) ||
                        (inputRate && (inputRate!=block.rate || speakers!=block.speakers))) resetStream();
                    generation=block.generation;
                    bool discontinuity=false;
                    const auto stamp=sourceClock.map(block.timestampNs,block.receivedNs,block.syncNs,
                                                      block.frames,block.rate,discontinuity);
                    if (discontinuity) {
                        resetStream(); generation=block.generation;
                        sourceClock.map(block.timestampNs,block.receivedNs,block.syncNs,block.frames,block.rate,discontinuity);
                    }
                    if (!resampler) {
                        const resample_info input{block.rate,AUDIO_FORMAT_FLOAT_PLANAR,speaker_layout(block.speakers)};
                        const resample_info output{16000,AUDIO_FORMAT_FLOAT_PLANAR,SPEAKERS_MONO};
                        resampler.reset(audio_resampler_create(&output,&input));
                        inputRate=block.rate; speakers=block.speakers;
                        if (!resampler) { status("ERROR",QString::fromUtf8("无法转换音频格式")); break; }
                    }
                    const uint8_t *planes[MAX_AV_PLANES]{};
                    for (uint32_t c=0;c<block.channels;++c)
                        planes[c]=reinterpret_cast<const uint8_t *>(block.samples.data()+size_t(c)*block.frames);
                    uint8_t *output[MAX_AV_PLANES]{};
                    uint32_t frames=0; uint64_t delay=0;
                    if (!audio_resampler_resample(resampler.get(),output,&frames,&delay,planes,block.frames)) continue;
                    if (outstanding>262144 || process.bytesToWrite()>32768 || clockUs()-block.receivedNs/1000>400000) {
                        queue_.reset(); resetStream(); continue;
                    }
                    const auto samples=reinterpret_cast<const float *>(output[0]);
                    bool finite=true;
                    for (uint32_t i=0;i<frames;++i) if (!std::isfinite(samples[i])) { finite=false; break; }
                    if (!finite) { resetStream(); continue; }
                    for (uint32_t start=0;start<frames;start+=2048) {
                        const auto number=std::min<uint32_t>(2048,frames-start);
                        const QByteArray payload(reinterpret_cast<const char *>(samples+start),qsizetype(number)*4);
                        const auto at=stamp/1000-int64_t(delay/1000)+int64_t(start)*1'000'000/16000;
                        if (!send(process,Frame::Audio,epoch_.load(),at,payload)) break;
                        outstanding+=payload.size();
                    }
                }
                if (process.bytesToWrite()) process.waitForBytesWritten(10);
            }
        }
        if (attached) {
            obs_source_remove_audio_capture_callback(target,audio,this);
            const auto signal=obs_source_get_signal_handler(target);
            for (auto name : {"media_pause","media_stopped","media_ended","media_restart"})
                signal_handler_disconnect(signal,name,mediaReset,this);
        }
        queue_.reset();
        if (process.state()!=QProcess::NotRunning) {
            send(process,Frame::Quit,epoch_.load()); process.waitForBytesWritten(100);
            process.closeWriteChannel();
            if (!process.waitForFinished(1500)) { process.kill(); process.waitForFinished(1500); }
        }
        if (!stop_.load() && !initial.restartNeeded(settings())) {
            std::lock_guard lock(captionMutex_);
            if (caption_.state!="ERROR") { caption_={}; caption_.state="ERROR";
                caption_.message=ready ? QString::fromUtf8("识别进程已停止，正在重试") : QString::fromUtf8("识别进程启动失败或超时"); }
        }
    }
    void run()
    {
        while (!stop_.load()) {
            const auto config=settings();
            if (!config.enabled) status("STOPPED");
            else if (config.input.isEmpty()) status("SETUP",QString::fromUtf8("请选择游戏音频来源"));
            else if (config.database.isEmpty()) status("SETUP",QString::fromUtf8("请选择字幕库文件或目录"));
            else {
                const auto database=findDatabase(config.database,config.traditional());
                auto *target=obs_get_source_by_uuid(config.input.toUtf8().constData());
                if (database.isEmpty()) status("ERROR",QString::fromUtf8("找不到字幕库：")+config.database);
                else if (!target || target==self_ || !(obs_source_get_output_flags(target)&OBS_SOURCE_AUDIO))
                    status("WAITING",QString::fromUtf8("等待所选音频来源"));
                else session(config,target,database);
                if (target) obs_source_release(target);
            }
            std::unique_lock lock(settingsMutex_);
            changed_.wait_for(lock,std::chrono::milliseconds(500));
        }
    }
public:
    explicit CaptionSource(obs_source_t *source, obs_data_t *values) : self_(source)
    {
        update(values);
        hotkey_=obs_hotkey_register_source(source,"radiosub.toggle",obs_module_text("Toggle"),toggle,this);
        proc_handler_add(obs_source_get_proc_handler(source),"void get_status(out string json)",getStatus,this);
        thread_=std::thread([this] { run(); });
    }
    ~CaptionSource()
    {
        stop_=true; changed_.notify_all();
        if (thread_.joinable()) thread_.join();
        obs_hotkey_unregister(hotkey_);
        if (texture_) { obs_enter_graphics(); gs_texture_destroy(texture_); obs_leave_graphics(); }
    }
    void update(obs_data_t *values)
    {
        Settings next;
        next.input=QString::fromUtf8(obs_data_get_string(values,"audio_source"));
        next.database=QString::fromUtf8(obs_data_get_string(values,"database"));
        next.language=QString::fromUtf8(obs_data_get_string(values,"database_language"));
        next.worker=QString::fromUtf8(obs_data_get_string(values,"worker_path"));
        next.config=QString::fromUtf8(obs_data_get_string(values,"engine_config"));
#ifdef _WIN32
        if (next.worker.isEmpty()) next.worker=moduleFile("worker/obs-radiosub-worker.exe");
#else
        if (next.worker.isEmpty()) next.worker=moduleFile("worker/obs-radiosub-worker");
#endif
        if (next.config.isEmpty()) next.config=moduleFile("engine.json");
        next.enabled=obs_data_get_bool(values,"enabled");
        next.offset=std::clamp(int(obs_data_get_int(values,"offset_ms")),-5000,5000);
        Appearance style;
        style.size=std::clamp(int(obs_data_get_int(values,"size")),0,2);
        style.position=Position(std::clamp(int(obs_data_get_int(values,"position")),0,2));
        style.language=std::clamp(int(obs_data_get_int(values,"captions")),0,2);
        style.font=QString::fromUtf8(obs_data_get_string(values,"font"));
        bool clear=false;
        {
            std::lock_guard lock(settingsMutex_);
            clear=settings_.restartNeeded(next) || settings_.offset!=next.offset;
            settings_=std::move(next); appearance_=std::move(style);
        }
        if (clear) { ++epoch_; status("SEARCHING"); }
        changed_.notify_all();
    }
    Caption snapshot()
    {
        std::lock_guard lock(captionMutex_);
        auto copy=caption_;
        if (copy.untilUs<=clockUs() || copy.epoch!=epoch_.load()) {
            copy.source.clear(); copy.translation.clear(); copy.kind.clear(); copy.audioId.clear();
        }
        return copy;
    }
    void tick()
    {
        obs_video_info info{};
        if (obs_get_video_info(&info)) { width_=info.base_width; height_=info.base_height; }
        Appearance style; bool traditional;
        { std::lock_guard lock(settingsMutex_); style=appearance_; traditional=settings_.traditional(); }
        const auto c=snapshot();
        // Expiry and confidence updates do not repaint identical visible text.
        const auto key=QString::number(width_.load())+"|"+QString::number(height_.load())+"|"+QString::number(style.size)+"|"+
            QString::number(int(style.position))+"|"+QString::number(style.language)+"|"+QString::number(traditional)+"|"+
            style.font+"|"+c.kind+"|"+c.source+"\x1f"+c.translation;
        if (key==presentation_) return;
        presentation_=key;
        image_=paintCaption(int(width_),int(height_),c,style,traditional);
        upload_=true;
    }
    void render()
    {
        if (image_.isNull()) return;
        if (upload_) {
            gs_texture_destroy(texture_);
            const uint8_t *data=image_.constBits();
            texture_=gs_texture_create(width_,height_,GS_RGBA,1,&data,0);
            upload_=false;
        }
        if (!texture_) return;
        auto *effect=obs_get_base_effect(OBS_EFFECT_DEFAULT);
        gs_effect_set_texture(gs_effect_get_param_by_name(effect,"image"),texture_);
        gs_blend_state_push();
        gs_blend_function(GS_BLEND_SRCALPHA,GS_BLEND_INVSRCALPHA);
        while (gs_effect_loop(effect,"Draw")) gs_draw_sprite(texture_,0,width_,height_);
        gs_blend_state_pop();
    }
    uint32_t width() const { return width_.load(); }
    uint32_t height() const { return height_.load(); }
};

void defaults(obs_data_t *settings)
{
    obs_data_set_default_bool(settings,"enabled",true);
    obs_data_set_default_string(settings,"database_language","auto");
    obs_data_set_default_int(settings,"size",1);
    obs_data_set_default_int(settings,"position",0);
    obs_data_set_default_int(settings,"captions",0);
#ifdef _WIN32
    obs_data_set_default_string(settings,"font","Microsoft YaHei UI");
#else
    obs_data_set_default_string(settings,"font","PingFang SC");
#endif
}

bool enumerate(void *param, obs_source_t *source)
{
    if (!(obs_source_get_output_flags(source)&OBS_SOURCE_AUDIO)) return true;
    obs_property_list_add_string(static_cast<obs_property_t *>(param),obs_source_get_name(source),obs_source_get_uuid(source));
    return true;
}
obs_properties_t *properties(void *data)
{
    auto *properties=obs_properties_create();
    obs_properties_add_bool(properties,"enabled",obs_module_text("Enabled"));
    auto *audio=obs_properties_add_list(properties,"audio_source",obs_module_text("AudioSource"),OBS_COMBO_TYPE_LIST,OBS_COMBO_FORMAT_STRING);
    obs_property_list_add_string(audio,obs_module_text("SelectAudio"),"");
    obs_enum_sources(enumerate,audio);
    obs_properties_add_path(properties,"database",obs_module_text("Database"),OBS_PATH_FILE,"SQLite (*.sqlite);;All files (*.*)",nullptr);
    obs_properties_add_text(properties,"database_help",obs_module_text("DatabaseHelp"),OBS_TEXT_INFO);
    auto *language=obs_properties_add_list(properties,"database_language",obs_module_text("DatabaseLanguage"),OBS_COMBO_TYPE_LIST,OBS_COMBO_FORMAT_STRING);
    obs_property_list_add_string(language,obs_module_text("Auto"),"auto");
    obs_property_list_add_string(language,"简体中文","zh-CN");
    obs_property_list_add_string(language,"繁體中文","zh-TW");
    auto *captions=obs_properties_add_list(properties,"captions",obs_module_text("Captions"),OBS_COMBO_TYPE_LIST,OBS_COMBO_FORMAT_INT);
    obs_property_list_add_int(captions,obs_module_text("Bilingual"),0);
    obs_property_list_add_int(captions,obs_module_text("ChineseOnly"),1);
    obs_property_list_add_int(captions,obs_module_text("OriginalOnly"),2);
    auto *size=obs_properties_add_list(properties,"size",obs_module_text("Size"),OBS_COMBO_TYPE_LIST,OBS_COMBO_FORMAT_INT);
    obs_property_list_add_int(size,obs_module_text("Small"),0); obs_property_list_add_int(size,obs_module_text("Medium"),1);
    obs_property_list_add_int(size,obs_module_text("Large"),2);
    auto *position=obs_properties_add_list(properties,"position",obs_module_text("Position"),OBS_COMBO_TYPE_LIST,OBS_COMBO_FORMAT_INT);
    obs_property_list_add_int(position,obs_module_text("BelowOfficial"),0);
    obs_property_list_add_int(position,obs_module_text("Top"),1);
    obs_property_list_add_int(position,obs_module_text("AboveOfficial"),2);
    obs_properties_add_int_slider(properties,"offset_ms",obs_module_text("Offset"),-5000,5000,10);
    obs_properties_add_text(properties,"offset_help",obs_module_text("OffsetHelp"),OBS_TEXT_INFO);
    obs_properties_add_text(properties,"font",obs_module_text("Font"),OBS_TEXT_DEFAULT);
    obs_properties_add_text(properties,"usage",obs_module_text("Usage"),OBS_TEXT_INFO);
    if (data) {
        const auto current=static_cast<CaptionSource *>(data)->snapshot();
        const auto label=(current.state+": "+current.message).toUtf8();
        obs_properties_add_text(properties,"status",label.constData(),OBS_TEXT_INFO);
    }
    return properties;
}

void registerSource()
{
    obs_source_info info{};
    info.id=sourceId;
    info.type=OBS_SOURCE_TYPE_INPUT;
    info.output_flags=OBS_SOURCE_VIDEO|OBS_SOURCE_CUSTOM_DRAW;
    info.get_name=[](void *) { return obs_module_text("SourceName"); };
    info.create=[](obs_data_t *settings,obs_source_t *source) -> void * { return new CaptionSource(source,settings); };
    info.destroy=[](void *data) { delete static_cast<CaptionSource *>(data); };
    info.update=[](void *data,obs_data_t *settings) { static_cast<CaptionSource *>(data)->update(settings); };
    info.get_defaults=defaults; info.get_properties=properties;
    info.get_width=[](void *data) { return static_cast<CaptionSource *>(data)->width(); };
    info.get_height=[](void *data) { return static_cast<CaptionSource *>(data)->height(); };
    info.video_tick=[](void *data,float) { static_cast<CaptionSource *>(data)->tick(); };
    info.video_render=[](void *data,gs_effect_t *) { static_cast<CaptionSource *>(data)->render(); };
    info.icon_type=OBS_ICON_TYPE_TEXT;
    obs_register_source(&info);
}
} // namespace radiosub
