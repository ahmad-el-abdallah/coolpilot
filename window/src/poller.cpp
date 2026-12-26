#include "poller.h"

#include "client.h"

Client *Poller::client = nullptr;

Poller::Poller(QObject *parent) : QObject(parent) {
    connect(&m_timer, &QTimer::timeout, this, &Poller::refresh);
    connect(this, &Poller::intervalChanged, this, [this] { if (m_timer.isActive()) m_timer.start(m_interval); });
    connect(client, &Client::seenChanged, this, &Poller::update);
    connect(this, &Poller::pathChanged, this, &Poller::update);
}

void Poller::setActive(bool active) {
    if (active == m_active)
        return;
    m_active = active;
    emit activeChanged();
    update();
}

void Poller::setPath(const QString &path) {
    if (path == m_path)
        return;
    m_path = path;
    ++m_generation;
    m_busy = false;
    if (m_loaded || m_data.isValid()) {
        m_data = QVariant();
        m_loaded = false;
        emit dataChanged();
    }
    emit pathChanged();
    if (m_running)
        refresh();
}

void Poller::update() {
    const bool run = m_active && client->seen() && !m_path.isEmpty();
    if (run == m_running)
        return;
    m_running = run;
    if (run) {
        refresh();
        m_timer.start(m_interval);
    } else {
        m_timer.stop();
    }
}

void Poller::refresh() {
    if (m_busy || m_path.isEmpty())
        return;
    m_busy = true;
    const int generation = m_generation;
    client->get(m_path, this, [this, generation](const QJsonValue &data, const QString &error) {
        if (generation != m_generation)
            return; // the question was for an address that has been changed since
        m_busy = false;
        if (error.isEmpty()) {
            m_data = data.toVariant();
            m_loaded = true;
            emit dataChanged();
        }
        if (error != m_error) {
            m_error = error;
            emit errorChanged();
        }
    });
}

void Poller::put(const QVariant &data) {
    m_data = data;
    m_loaded = true;
    emit dataChanged();
}
