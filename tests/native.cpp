// SPDX-License-Identifier: GPL-3.0-only
#include "audio.hpp"
#include "caption.hpp"
#include "database.hpp"
#include <obs-module.h>
#include <util/platform.h>
#include <util/base.h>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <chrono>
#include <atomic>
#include <iostream>
#include <stdexcept>
#include <thread>

using namespace radiosub;
void check(bool condition, const char *message) { if (!condition) throw std::runtime_error(message); }
std::atomic<int> obsErrors{0};
log_handler_t originalLogHandler=nullptr;
void *originalLogParam=nullptr;
void checkedLog(int level,const char *format,va_list args,void *)
{
    if (level==LOG_ERROR) ++obsErrors;
    if (originalLogHandler) originalLogHandler(level,format,args,originalLogParam);
}

void databaseTests()
{
    QTemporaryDir temporary(QDir::tempPath()+"/radiosub-字幕-XXXXXX");
    check(temporary.isValid(),"temporary directory");
    const QString names[]={"Radio_library_CHS.sqlite","library.sqlite","Radio_library_CHT.sqlite"};
    for (int combination=0;combination<8;++combination) {
        for (int i=0;i<3;++i) {
            QFile file(temporary.filePath(names[i]));
            file.remove();
            if (combination&(1<<i)) check(file.open(QIODevice::WriteOnly),"create fixture");
        }
        for (int traditional=0;traditional<2;++traditional) {
            QString expected;
            const int order[]={traditional ? 2 : 0,1,traditional ? 0 : 2};
            for (int i:order) if (combination&(1<<i)) { expected=temporary.filePath(names[i]); break; }
            check(findDatabase(temporary.path(),bool(traditional))==expected,"database language fallback");
        }
    }
    check(findDatabase(temporary.filePath(names[0]),true)==temporary.filePath(names[0]),"explicit file wins");
    check(findDatabase(temporary.filePath("missing"),false).isEmpty(),"missing path not created");
    for (const auto &name:names) QFile::remove(temporary.filePath(name));
    QDir().mkdir(temporary.filePath(names[0]));
    check(findDatabase(temporary.path(),false).isEmpty(),"same-named directory excluded");
}

void audioTests()
{
    AudioQueue queue;
    float channel[]={.25f,.5f,.75f,1.f};
    const float *planes[]={channel,channel};
    for (int i=0;i<64;++i) check(queue.push(planes,4,48000,2,2,i,100,250'000'000,false),"audio enqueue");
    check(!queue.push(planes,4,48000,2,2,64,100,250'000'000,false),"queue is bounded");
    AudioBlock block;
    check(queue.pop(block),"queued audio available");
    check(block.samples.size()==8 && block.samples[0]==.25f && block.syncNs==250'000'000,"PCM planes copied");
    queue.reset(); check(!queue.pop(block),"reset discards queued audio");
    check(queue.push(planes,4,48000,2,2,100,100,0,false) && queue.pop(block) && block.generation>1,"fresh timeline follows reset");
    std::thread producer([&] {
        for (int i=0;i<10000;++i)
            while (!queue.push(planes,4,48000,2,2,i,100,0,false)) std::this_thread::yield();
    });
    bool ordered=true;
    for (int i=0;i<10000;++i) {
        while (!queue.pop(block)) std::this_thread::yield();
        if (block.timestampNs!=i || block.samples[0]!=.25f) ordered=false;
    }
    producer.join(); check(ordered,"producer/consumer contention preserves every PCM block in order");
    SourceClock clock;
    bool jump=false;
    const int64_t now=300'000'000'000LL;
    check(clock.map(0,now,250'000'000,960,48000,jump)==now+250'000'000,"media PTS maps to host plus source offset");
    check(!jump,"first block");
    check(clock.map(20'000'000,now+20'000'000,250'000'000,960,48000,jump)==now+270'000'000,"media time advances");
    clock.map(40'000'000,now+40'000'000,350'000'000,960,48000,jump);
    check(jump,"changing source offset resets timeline");
    clock.map(500'000'000,now+500'000'000,350'000'000,960,48000,jump);
    clock.map(0,now+520'000'000,350'000'000,960,48000,jump);
    check(jump,"replay/seek backwards resets timeline");
    clock={};
    check(clock.map(now,now+1'000'000,100'000'000,960,48000,jump)==now+100'000'000,"capture host PTS offset counted once");
}

void renderTests(const QString &preview)
{
    Appearance appearance;
#ifdef _WIN32
    appearance.font="Microsoft YaHei UI";
#else
    appearance.font="PingFang SC";
#endif
    const auto band=captionBand(1920,1080,appearance);
    check(std::abs(band.fontPx-27.)<.01,"medium size matches existing Veyra 27px at1080p");
    check(band.rect.top()>=1080*.86 && band.rect.bottom()<=1080*.951,"lower captions avoid native subtitle band");
    appearance.position=Position::AboveOfficial;
    check(captionBand(1920,1080,appearance).rect.bottom()<1080*.76,"above captions clear native subtitle band");
    check(captionPrefix("radio",false)==QString::fromUtf8("电台:\xc2\xa0"),"radio source label");
    check(captionPrefix("radio",true)==QString::fromUtf8("電台:\xc2\xa0"),"traditional source label");
    check(captionPrefix("podcast",false)==QString::fromUtf8("播客:\xc2\xa0"),"podcast source label");
    Caption caption;
    caption.kind="radio"; caption.source="You're listening to the radio.";
    caption.translation=QString::fromUtf8("欢迎收听电台，我们即将回到节目。");
    appearance.position=Position::BelowOfficial;
    const auto image=paintCaption(1920,1080,caption,appearance,false);
    size_t pink=0,white=0,visible=0;
    for (int y=0;y<image.height();++y) for (int x=0;x<image.width();++x) {
        const auto pixel=image.pixelColor(x,y);
        if (pixel.alpha()<200) continue;
        ++visible;
        check(y>=int(band.rect.top()) && y<=int(band.rect.bottom()),"all glyphs stay in lower caption band");
        if (pixel.red()>190 && pixel.blue()>120 && pixel.green()<180 && pixel.red()>pixel.green()+40) ++pink;
        if (pixel.red()>225 && pixel.green()>225 && pixel.blue()>225) ++white;
    }
    std::cout << "Rendered pixels: pink=" << pink << " white=" << white << " visible=" << visible << '\n';
    if (!preview.isEmpty()) {
        QDir().mkpath(preview);
        for (int position=0;position<3;++position) for (int size=0;size<3;++size) {
            appearance.position=Position(position); appearance.size=size;
            auto frame=paintCaption(1920,1080,caption,appearance,false);
            check(frame.save(QDir(preview).filePath(QString("position-%1-size-%2.png").arg(position).arg(size))),"save preview");
        }
    }
    check(pink>10 && white>50 && visible>100,"pink prefix and white text actually rendered");
    int previousWidth=0;
    for (int size=0;size<3;++size) {
        appearance.position=Position::BelowOfficial; appearance.size=size;
        const auto frame=paintCaption(1920,1080,caption,appearance,false);
        int left=frame.width(),right=0;
        for (int y=0;y<frame.height();++y) for (int x=0;x<frame.width();++x) {
            if (frame.pixelColor(x,y).alpha()>100) { left=std::min(left,x); right=std::max(right,x); }
        }
        check(right-left>previousWidth,"actual small, medium and large glyphs increase in size");
        previousWidth=right-left;
    }
}

QJsonObject sourceStatus(obs_source_t *source)
{
    calldata_t values; calldata_init(&values);
    check(proc_handler_call(obs_source_get_proc_handler(source),"get_status",&values),"plugin status procedure");
    const auto object=QJsonDocument::fromJson(calldata_string(&values,"json")).object();
    calldata_free(&values); return object;
}

void moduleTests(const QString &modulePath, const QString &dataPath, const QString &fixture)
{
    base_get_log_handler(&originalLogHandler,&originalLogParam);
    base_set_log_handler(checkedLog,nullptr);
    check(obs_startup("en-US",nullptr,nullptr),"libobs starts");
    obs_module_t *module=nullptr;
    check(obs_open_module(&module,modulePath.toUtf8().constData(),dataPath.toUtf8().constData())==MODULE_SUCCESS,"plugin dynamic library loads");
    check(obs_init_module(module),"plugin registers with libobs");
    obs_source_t *game=nullptr;
    obs_data_t *settings=obs_data_create(); obs_data_set_bool(settings,"enabled",!fixture.isEmpty());
    if (!fixture.isEmpty()) {
        obs_audio_info audioInfo{48000,SPEAKERS_STEREO};
        check(obs_reset_audio(&audioInfo),"OBS audio pipeline initialized");
        obs_source_info input{};
        input.id="radiosub_test_audio"; input.type=OBS_SOURCE_TYPE_INPUT; input.output_flags=OBS_SOURCE_AUDIO;
        input.get_name=[](void *) { return "Synthetic game audio"; };
        input.create=[](obs_data_t *,obs_source_t *source)->void * { return source; };
        input.destroy=[](void *) {};
        obs_register_source(&input);
        game=obs_source_create("radiosub_test_audio","Game audio",nullptr,nullptr);
        check(game!=nullptr,"synthetic OBS source created");
        obs_source_set_sync_offset(game,250'000'000);
        obs_data_set_string(settings,"audio_source",obs_source_get_uuid(game));
        obs_data_set_string(settings,"database",QDir(fixture).filePath("Radio_library_CHT.sqlite").toUtf8().constData());
        obs_data_set_string(settings,"database_language","zh-TW");
    }
    auto *caption=obs_source_create("radiosub_caption_source","RadioSub test",settings,nullptr);
    obs_data_release(settings);
    check(caption!=nullptr,"caption source can be created");
    auto *properties=obs_source_properties(caption);
    check(properties && obs_properties_get(properties,"audio_source") && obs_properties_get(properties,"database"),"source properties available");
    obs_properties_destroy(properties);
    const auto result=sourceStatus(caption);
    check(result.contains("state"),"status readback works");
    if (!fixture.isEmpty()) {
        bool ready=false;
        const auto start=os_gettime_ns();
        while (os_gettime_ns()-start<95'000'000'000ULL) {
            const auto status=sourceStatus(caption);
            if (status.value("state")=="SEARCHING" && status.value("message").toString().isEmpty() &&
                os_gettime_ns()-start>1'000'000'000ULL) { ready=true; break; }
            if (status.value("state")=="ERROR") throw std::runtime_error(status.value("message").toString().toStdString());
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        check(ready,"frozen worker starts inside OBS plugin");
        QFile raw(QDir(fixture).filePath("radio-noisy-16k-mono.f32le"));
        check(raw.open(QIODevice::ReadOnly),"noisy audio fixture");
        bool bilingual=false,english=false;
        const auto streamStartNs=os_gettime_ns();
        const int64_t firstTimestampUs=int64_t(streamStartNs/1000);
        const auto began=std::chrono::steady_clock::now();
        uint64_t frame=0;
        while (!raw.atEnd()) {
            const auto bytes=raw.read(320*4);
            obs_source_audio audio{}; audio.data[0]=reinterpret_cast<const uint8_t *>(bytes.constData());
            audio.frames=uint32_t(bytes.size()/4); audio.samples_per_sec=16000;
            audio.format=AUDIO_FORMAT_FLOAT; audio.speakers=SPEAKERS_MONO;
            // A source's PTS follows sample time, even when its producer thread
            // is briefly descheduled. Do not stamp catch-up blocks as simultaneous.
            audio.timestamp=streamStartNs+frame*1'000'000'000ULL/16000;
            obs_source_output_audio(game,&audio);
            frame+=audio.frames;
            const auto got=sourceStatus(caption);
            if (got.value("audio_id")=="station" && got.value("source_text")=="Live from the station." &&
                got.value("translated_text")==QString::fromUtf8("電台現場。")) {
                bilingual=true;
                check(std::abs(got.value("valid_until_us").toDouble()-double(firstTimestampUs)-3'350'000.)<120'000.,
                      "OBS source sync offset included exactly once in cue deadline");
            }
            if (got.value("source_text")=="English-only fallback." && got.value("translated_text").toString().isEmpty()) english=true;
            if (bilingual && english) break;
            std::this_thread::sleep_until(began+std::chrono::microseconds(frame*1'000'000/16000));
        }
        std::cout << "OBS stream captions: bilingual=" << bilingual << " English=" << english << '\n';
        std::cout << QJsonDocument(sourceStatus(caption)).toJson(QJsonDocument::Compact).constData() << '\n';
        check(sourceStatus(caption).value("dropped_blocks").toInt()==0,"realtime source delivers PCM without queue drops");
        check(bilingual,"OBS PCM -> frozen worker -> bilingual caption");
        check(english,"OBS PCM -> frozen worker -> English fallback");
        check(!sourceStatus(caption).value("source_text").toString().isEmpty(),"mute test starts with a visible cue");
        obs_source_set_muted(game,true);
        // No more PCM: muting must also clear an intermittent source.
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        const auto muted=sourceStatus(caption);
        check(muted.value("source_text").toString().isEmpty() && muted.value("state")=="MUTED","mute clears old caption");
        const auto mutedEpoch=muted.value("stream_epoch");
        float silence[320]{};
        const auto muteBegan=std::chrono::steady_clock::now();
        const auto muteStamp=os_gettime_ns();
        for (int i=0;i<90;++i) {
            obs_source_audio silent{}; silent.data[0]=reinterpret_cast<const uint8_t *>(silence);
            silent.frames=320; silent.samples_per_sec=16000; silent.format=AUDIO_FORMAT_FLOAT;
            silent.speakers=SPEAKERS_MONO; silent.timestamp=muteStamp+uint64_t(i)*20'000'000;
            obs_source_output_audio(game,&silent);
            std::this_thread::sleep_until(muteBegan+std::chrono::milliseconds((i+1)*20));
        }
        const auto stillMuted=sourceStatus(caption);
        check(stillMuted.value("stream_epoch")==mutedEpoch && stillMuted.value("dropped_blocks").toInt()==0,
              "continuing muted PCM drains without overflow or repeated resets");
    }
    obs_source_release(caption);
    // This audio-only harness has no video thread, so the convenience
    // obs_wait_for_destroy_queue() returns early. A queued barrier waits for
    // the actual destroy thread before the libobs context is torn down.
    obs_queue_task(OBS_TASK_DESTROY,[](void *) {},nullptr,true);
    if (game) obs_source_release(game);
    obs_queue_task(OBS_TASK_DESTROY,[](void *) {},nullptr,true);
    obs_shutdown();
    base_set_log_handler(originalLogHandler,originalLogParam);
    check(obsErrors.load()==0,"OBS lifecycle completed without error logs");
    std::cout << "OBS module load, source creation and shutdown passed\n";
}

int main(int argc,char **argv)
{
    QGuiApplication app(argc,argv);
    const auto args=app.arguments();
    auto option=[&](const QString &name) { const int at=args.indexOf(name); return at>=0 && at+1<args.size() ? args[at+1] : QString{}; };
    try {
        const auto preview=option("--preview").isEmpty() ? qEnvironmentVariable("RADIOSUB_PREVIEW_DIR") : option("--preview");
        databaseTests(); audioTests(); renderTests(preview);
        if (!option("--module").isEmpty()) moduleTests(option("--module"),option("--data"),option("--fixture"));
        std::cout << "Database fallback, PCM queue, timestamps and caption rendering passed\n";
        return 0;
    } catch (const std::exception &error) { std::cerr << error.what() << '\n'; return 1; }
}
