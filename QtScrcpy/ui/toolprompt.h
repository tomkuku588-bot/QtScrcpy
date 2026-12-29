#pragma once

#include <QDialog>
#include <QDialogButtonBox>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace ToolPrompt
{
    enum Choice
    {
        Cancel,
        Primary,
        Secondary
    };

    inline Choice show(QWidget *parent, const QString &title, const QString &message, const QString &action = {}, const QString &other = {})
    {
        QDialog dialog(parent);
        dialog.setWindowTitle(title);
        auto layout = new QVBoxLayout(&dialog);
        auto label = new QLabel(message);
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(true);
        label->setMinimumWidth(320);
        label->setTextInteractionFlags(Qt::TextSelectableByMouse);
        layout->addWidget(label);
        auto buttons = new QDialogButtonBox;
        auto close = buttons->addButton(action.isEmpty() ? QDialogButtonBox::Close : QDialogButtonBox::Cancel);
        QObject::connect(close, &QPushButton::clicked, &dialog, &QDialog::reject);
        if (!action.isEmpty()) {
            auto primary = buttons->addButton(QDialogButtonBox::Ok);
            primary->setText(action);
            primary->setAutoDefault(false);
            QObject::connect(primary, &QPushButton::clicked, &dialog, &QDialog::accept);
        }
        if (!other.isEmpty()) {
            auto alternate = buttons->addButton(other, QDialogButtonBox::ActionRole);
            QObject::connect(alternate, &QPushButton::clicked, &dialog, [&dialog]() { dialog.done(Secondary); });
        }
        layout->addWidget(buttons);
        close->setDefault(true);
        close->setFocus();
        return Choice(dialog.exec());
    }
} // namespace ToolPrompt
