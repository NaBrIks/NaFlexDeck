// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
using NaFlexDeck.Configuration;

namespace NaFlexDeck.Editor;

internal sealed class EditDialog : Form
{
    private readonly TableLayoutPanel fields = new()
    {
        Dock = DockStyle.Fill, AutoSize = true, ColumnCount = 2, Padding = new Padding(8)
    };
    private readonly Button save = new() { Text = "Сохранить", AutoSize = true };
    private readonly ErrorProvider errors = new() { BlinkStyle = ErrorBlinkStyle.NeverBlink };
    private readonly ToolTip details = new();
    private readonly Func<Control?> validateAndSave;

    private EditDialog(string title, Func<EditDialog, Func<Control?>> build)
    {
        Text = title;
        Font = SystemFonts.MessageBoxFont ?? Control.DefaultFont;
        AutoScaleMode = AutoScaleMode.Font;
        StartPosition = FormStartPosition.CenterParent;
        FormBorderStyle = FormBorderStyle.FixedDialog;
        MinimizeBox = MaximizeBox = ShowInTaskbar = false;
        AutoSize = true;
        AutoSizeMode = AutoSizeMode.GrowAndShrink;
        fields.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
        fields.ColumnStyles.Add(new ColumnStyle(SizeType.Absolute, 360));
        Controls.Add(fields);
        errors.ContainerControl = this;
        validateAndSave = build(this);
        var cancel = new Button { Text = "Отмена", DialogResult = DialogResult.Cancel, AutoSize = true };
        var buttons = new FlowLayoutPanel { AutoSize = true, Dock = DockStyle.Fill };
        buttons.Controls.AddRange([save, cancel]);
        fields.Controls.Add(buttons, 1, fields.RowCount++);
        AcceptButton = save;
        CancelButton = cancel;
        save.Click += (_, _) => Save();
    }

    public static EditDialog ForKey(Key key, bool obsConfigured, Action<Key> commit) =>
        new("Действие кнопки", dialog =>
        {
            var label = dialog.Field("Подпись", key.Label);
            var initial = Actions.Describe(key);
            var action = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, DisplayMember = "Name" };
            var choices = Actions.Catalog.Where(item => obsConfigured || item.Id is Actions.LabelOnly or Actions.Launch)
                .ToList();
            if (choices.All(item => item.Id != initial.Id))
                choices.Add(initial);
            action.Items.AddRange(choices.Cast<object>().ToArray());
            action.SelectedIndex = choices.FindIndex(item => item.Id == initial.Id);
            dialog.Row("Действие", action);
            string TargetLabel(ActionDescription item) => item.Arguments switch
            {
                ActionArguments.Scene => "Имя сцены",
                ActionArguments.Process => "Программа",
                _ => "Цель"
            };
            var target = dialog.Field(TargetLabel(initial), initial.Arguments == ActionArguments.Scene
                ? key.Scene : key.Executable);
            var caption = (Label)dialog.fields.GetControlFromPosition(0, 2)!;
            var originalArguments = string.Join(Environment.NewLine, key.Arguments ?? []);
            var arguments = dialog.Field("Аргументы", originalArguments, multiline: true);
            dialog.details.SetToolTip(arguments, "Один аргумент на строку.");

            void Update()
            {
                var selected = (ActionDescription)action.SelectedItem!;
                caption.Text = TargetLabel(selected);
                target.AccessibleName = caption.Text;
                target.Enabled = selected.Arguments != ActionArguments.None;
                arguments.Enabled = selected.Arguments == ActionArguments.Process;
            }
            action.SelectedIndexChanged += (_, _) =>
            {
                var selected = (ActionDescription)action.SelectedItem!;
                target.Text = selected.Arguments == ActionArguments.Scene ? key.Scene : key.Executable;
                Update();
            };
            Update();

            return () =>
            {
                if (!Profile.ValidLabel(label.Text))
                    return dialog.Invalid(label, "Введите однострочную подпись до 80 байт UTF-8.");
                var selected = (ActionDescription)action.SelectedItem!;
                if (selected.Arguments != ActionArguments.None && string.IsNullOrWhiteSpace(target.Text))
                    return dialog.Invalid(target, "Укажите имя сцены или путь к программе.");

                var changed = selected.Id == initial.Id
                    ? key with { Label = label.Text.Trim() }
                    : key with { Label = label.Text.Trim(), Scene = null, Executable = null, Arguments = null,
                        ObsAction = selected.Id is Actions.LabelOnly or Actions.Launch ? null : selected.Id };
                changed = selected.Arguments switch
                {
                    ActionArguments.Scene => changed with { Scene = target.Text.Trim() },
                    ActionArguments.Process => changed with { Executable = target.Text.Trim(),
                        Arguments = arguments.Text == originalArguments ? key.Arguments :
                            arguments.Text.Length == 0 ? [] : arguments.Lines },
                    _ => changed
                };
                commit(changed);
                return null;
            };
        });

    public static EditDialog ForObs(ObsSettings? settings, Action<ObsSettings> commit) =>
        new("Подключение OBS", dialog =>
        {
            var address = dialog.Field("Адрес", settings?.Address ?? "ws://127.0.0.1:4455");
            var mic = dialog.Field("Микрофон", settings?.Microphone);
            var desktop = dialog.Field("Звук ПК", settings?.DesktopAudio);
            dialog.details.SetToolTip(mic, "Пустое поле использует глобальный вход Mic/Aux.");
            dialog.details.SetToolTip(desktop, "Пустое поле использует глобальный вход Desktop Audio.");
            return () =>
            {
                if (!Profile.ValidObsAddress(address.Text.Trim()))
                    return dialog.Invalid(address, "Укажите адрес ws:// или wss://.");
                commit(new ObsSettings(address.Text.Trim(), mic.Text.Trim(), desktop.Text.Trim())
                    { Extra = settings?.Extra });
                return null;
            };
        });

    private TextBox Field(string label, string? value, bool multiline = false)
    {
        var box = new TextBox { Text = value ?? "", Multiline = multiline };
        if (multiline) { box.Height = 72; box.ScrollBars = ScrollBars.Vertical; }
        Row(label, box);
        return box;
    }

    private void Row(string label, Control input)
    {
        var index = fields.RowCount++;
        fields.Controls.Add(new Label { Text = label, AutoSize = true, Anchor = AnchorStyles.Left }, 0, index);
        input.Anchor = AnchorStyles.Left | AnchorStyles.Right;
        input.Margin = new Padding(3, 3, 20, 3);
        input.AccessibleName = label;
        fields.Controls.Add(input, 1, index);
    }

    private Control Invalid(Control control, string error)
    {
        errors.SetError(control, error);
        return control;
    }

    private void Save()
    {
        errors.Clear();
        details.SetToolTip(save, null);
        save.ForeColor = SystemColors.ControlText;
        try
        {
            if (validateAndSave() is { } invalid) { invalid.Focus(); return; }
            DialogResult = DialogResult.OK;
        }
        catch (Exception error) when (error is IOException or InvalidDataException or UnauthorizedAccessException)
        {
            save.ForeColor = Color.Firebrick;
            details.SetToolTip(save, error.Message);
        }
    }

    protected override void Dispose(bool disposing)
    {
        if (disposing) { errors.Dispose(); details.Dispose(); }
        base.Dispose(disposing);
    }
}
