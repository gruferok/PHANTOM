#pragma once

#include <QString>
#include <QMutex>
#include "include/global/HTTPRequestHelper.hpp"
#ifndef Q_MOC_RUN
#include <core/server/gen/libcore.pb.h>
#endif

class DataViewHtmlGenerator {
public:
    struct DownloadPanelState {
        bool visible = false;
        DownloadProgressReport report;
    };

    struct SpeedtestPanelState {
        enum class Kind { Speed, Country };
        bool visible = false;
        Kind kind = Kind::Speed;
        QString profileName;
        QString dlSpeed;
        QString ulSpeed;
        QString serverCountryFlag;
        QString serverCountry;
        QString serverName;
        int totalProfiles = 0;
    };

    struct LatencyTestPanelState {
        enum class Kind { Url, Ip };
        bool visible = false;
        Kind kind = Kind::Url;
        int totalProfiles = 0;
    };

    // Lowest priority of all panels: it reports steady state rather than a
    // running job, so anything transient takes the space instead.
    struct AutoSelectorPanelState {
        bool visible = false;
        QString summary;
        QString detail;
    };

    // A pipeline run in progress: which stage, and how far through it.
    //
    // Its own panel rather than reuse of the latency one: a run drives that one
    // too, through TestRunner, and the two would overwrite each other every
    // time a ping stage started.
    void seedPipeline(const QString &groupName);
    void setPipelineStage(int stageIndex, int stageCount, const QString &stageName, int total);
    void setPipelineProgress(int done, int total);
    void clearPipeline();

    void setDownloadReport(const DownloadProgressReport &report, bool show);

    void seedSpeedTest(int totalProfiles);

    void setSpeedtestProgress(const QString &profileName, const libcore::SpeedTestResult &result);

    void seedLatencyTest(LatencyTestPanelState::Kind kind, int totalProfiles);

    // Empty summary hides the panel.
    void setAutoSelectorStatus(const QString &summary, const QString &detail);

    void clearTestSections();

    void addTestProgress(int count = 1);

    QString buildHtml();

private:
    static QString getProgressBar(long long current, long long total);

    // The *SectionHtml helpers assume buildHtml already holds mu_.
    QString downloadSectionHtml();

    QString speedtestSectionHtml();

    QString latencyTestSectionHtml();

    QString autoSelectorSectionHtml();

    QString pipelineSectionHtml();

    // Pool threads seed panels while buildHtml reads them; QStrings need more
    // than the atomic counter below.
    mutable QMutex mu_;

    DownloadPanelState download_ = {};
    SpeedtestPanelState speedtest_ = {};
    LatencyTestPanelState latencyTest_ = {};
    struct PipelinePanelState {
        bool visible = false;
        QString groupName;
        QString stageName;
        int stageIndex = 0;
        int stageCount = 0;
        int done = 0;
        int total = 0;
    };

    AutoSelectorPanelState autoSelector_ = {};
    PipelinePanelState pipeline_ = {};

    std::atomic<int> testProgress{0};
};
