// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
using System.Text.Json;
using NaFlexDeck.Configuration;

namespace NaFlexDeck.Editor;

internal sealed class ProfileForm : Form
{
    private readonly DataGridView grid = new()
    {
        Dock = DockStyle.Fill, Margin = Padding.Empty, ReadOnly = true,
        AllowUserToAddRows = false, AllowUserToDeleteRows = false, AllowUserToResizeRows = false,
        RowHeadersVisible = false, MultiSelect = false, SelectionMode = DataGridViewSelectionMode.FullRowSelect,
        AutoSizeColumnsMode = DataGridViewAutoSizeColumnsMode.Fill,
        ClipboardCopyMode = DataGridViewClipboardCopyMode.EnableWithoutHeaderText,
        BackgroundColor = SystemColors.Window
    };
    private readonly TextBox[] filters =
    [
        new() { PlaceholderText = "Подпись", AccessibleName = "Фильтр по подписи" },
        new() { PlaceholderText = "Действие", AccessibleName = "Фильтр по действию" },
        new() { PlaceholderText = "Цель", AccessibleName = "Фильтр по цели" }
    ];
    private readonly Label fileName = new() { AutoEllipsis = true, Dock = DockStyle.Fill, TextAlign = ContentAlignment.MiddleLeft };
    private readonly Button obs = new() { Text = "OBS…", AutoSize = true, Enabled = false };
    private readonly Button info = new() { Text = "ⓘ", Width = 30, FlatStyle = FlatStyle.Flat, AccessibleName = "Сведения о профиле" };
    private readonly ToolTip tooltip = new();
    private ProfileFile? file;
    private string? issue;
    private int sortColumn = 1;
    private bool descending;

    public ProfileForm(string? initialPath)
    {
        Text = "NaFlexDeck · Редактор профилей";
        Font = SystemFonts.MessageBoxFont ?? Control.DefaultFont;
        AutoScaleMode = AutoScaleMode.Font;
        ClientSize = new Size(750, 350);
        MinimumSize = new Size(540, 250);
        var layout = new TableLayoutPanel { Dock = DockStyle.Fill, ColumnCount = 1, RowCount = 3, Padding = new Padding(6) };
        layout.RowStyles.Add(new RowStyle(SizeType.AutoSize));
        layout.RowStyles.Add(new RowStyle(SizeType.AutoSize));
        layout.RowStyles.Add(new RowStyle(SizeType.Percent, 100));
        var toolbar = new TableLayoutPanel { ColumnCount = 4, Dock = DockStyle.Fill, AutoSize = true };
        toolbar.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
        toolbar.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100));
        toolbar.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
        toolbar.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
        var open = new Button { Text = "Открыть…", AutoSize = true };
        info.FlatAppearance.BorderSize = 0;
        toolbar.Controls.Add(open, 0, 0);
        toolbar.Controls.Add(fileName, 1, 0);
        toolbar.Controls.Add(obs, 2, 0);
        toolbar.Controls.Add(info, 3, 0);
        layout.Controls.Add(toolbar, 0, 0);

        var search = new TableLayoutPanel { ColumnCount = 4, Dock = DockStyle.Fill, AutoSize = true };
        search.ColumnStyles.Add(new ColumnStyle(SizeType.Absolute, 85));
        search.Controls.Add(new Label { Text = "Фильтры", Anchor = AnchorStyles.Left, AutoSize = true }, 0, 0);
        for (var i = 0; i < filters.Length; i++)
        {
            search.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, i == 2 ? 46 : 27));
            filters[i].Dock = DockStyle.Fill;
            search.Controls.Add(filters[i], i + 1, 0);
            filters[i].TextChanged += (_, _) => RefreshRows();
        }
        layout.Controls.Add(search, 0, 1);

        grid.RowTemplate.Height = 25;
        grid.DefaultCellStyle.WrapMode = DataGridViewTriState.False;
        grid.Columns.Add(new DataGridViewButtonColumn
        {
            HeaderText = "", Text = "Изменить", UseColumnTextForButtonValue = true,
            AutoSizeMode = DataGridViewAutoSizeColumnMode.None, Width = 86, Resizable = DataGridViewTriState.False
        });
        grid.Columns.Add(Column("Подпись", 27));
        grid.Columns.Add(Column("Действие", 27));
        grid.Columns.Add(Column("Цель", 46));
        layout.Controls.Add(grid, 0, 2);
        Controls.Add(layout);

        open.Click += (_, _) =>
        {
            using var picker = new OpenFileDialog { Filter = "Профили JSON (*.json)|*.json", FileName = file?.Path ?? "" };
            if (picker.ShowDialog(this) == DialogResult.OK) Open(picker.FileName);
        };
        obs.Click += (_, _) => EditObs();
        info.Click += (_, _) => MessageBox.Show(this, issue ?? file?.Path ?? "Откройте профиль NaFlexDeck в формате JSON.", "Профиль");
        grid.ColumnHeaderMouseClick += (_, evt) =>
        {
            if (evt.ColumnIndex < 1) return;
            descending = sortColumn == evt.ColumnIndex && !descending;
            sortColumn = evt.ColumnIndex;
            RefreshRows();
        };
        grid.CellContentClick += (_, evt) =>
        {
            if (evt.RowIndex >= 0 && evt.ColumnIndex == 0 && grid.Rows[evt.RowIndex].Tag is string key)
                EditKey(key);
        };
        fileName.Text = "Выберите профиль JSON";
        if (initialPath is not null) Open(initialPath);
    }

    private static DataGridViewTextBoxColumn Column(string label, float weight) => new()
    {
        HeaderText = label, FillWeight = weight, SortMode = DataGridViewColumnSortMode.Programmatic,
        MinimumWidth = 80
    };

    private void Open(string path)
    {
        try
        {
            var candidate = new ProfileFile(path);
            candidate.Load();
            file = candidate;
            fileName.Text = Path.GetFileName(candidate.Path);
            tooltip.SetToolTip(fileName, candidate.Path);
            obs.Enabled = true;
            issue = null;
            RefreshRows();
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or JsonException
                                      or InvalidDataException or ArgumentException)
        {
            issue = error.Message;
        }
        info.ForeColor = issue is null ? SystemColors.ControlText : Color.Firebrick;
        tooltip.SetToolTip(info, issue ?? "Сведения о профиле");
    }

    private void EditKey(string id)
    {
        var current = file!;
        using var dialog = EditDialog.ForKey(current.Value.Keys[id], current.Value.Obs is not null, key =>
        {
            var keys = new Dictionary<string, Key>(current.Value.Keys) { [id] = key };
            current.Save(current.Value with { Keys = keys });
        });
        if (dialog.ShowDialog(this) == DialogResult.OK) RefreshRows(id);
    }

    private void EditObs()
    {
        var current = file!;
        using var dialog = EditDialog.ForObs(current.Value.Obs,
            settings => current.Save(current.Value with { Obs = settings }));
        dialog.ShowDialog(this);
    }

    private void RefreshRows(string? preferred = null)
    {
        if (file is null) return;
        var selected = preferred ?? grid.CurrentRow?.Tag as string;
        var first = grid.FirstDisplayedScrollingRowIndex;
        var rows = file.Value.Keys.Select(pair =>
        {
            var key = pair.Value;
            var action = Actions.Describe(key);
            var target = action.Arguments switch
            {
                ActionArguments.Scene => key.Scene,
                ActionArguments.Process => key.Executable,
                _ => null
            };
            return (pair.Key, Cells: new[] { key.Label, action.Name, target ?? "" });
        }).Where(row => row.Cells.Select((cell, i) => cell.Contains(filters[i].Text,
            StringComparison.CurrentCultureIgnoreCase)).All(match => match));

        var sorted = descending
            ? rows.OrderByDescending(row => row.Cells[sortColumn - 1], StringComparer.CurrentCultureIgnoreCase)
            : rows.OrderBy(row => row.Cells[sortColumn - 1], StringComparer.CurrentCultureIgnoreCase);
        grid.SuspendLayout();
        grid.Rows.Clear();
        foreach (var row in sorted)
        {
            var item = grid.Rows[grid.Rows.Add("", row.Cells[0], row.Cells[1], row.Cells[2])];
            item.Tag = row.Key;
            for (var i = 0; i < row.Cells.Length; i++) item.Cells[i + 1].ToolTipText = row.Cells[i];
            if (row.Key == selected) grid.CurrentCell = item.Cells[0];
        }
        foreach (DataGridViewColumn column in grid.Columns.Cast<DataGridViewColumn>().Skip(1))
            column.HeaderCell.SortGlyphDirection = column.Index != sortColumn ? SortOrder.None :
                descending ? SortOrder.Descending : SortOrder.Ascending;
        if (first >= 0 && first < grid.RowCount) grid.FirstDisplayedScrollingRowIndex = first;
        grid.ResumeLayout();
    }

    protected override void Dispose(bool disposing)
    {
        if (disposing) tooltip.Dispose();
        base.Dispose(disposing);
    }
}
