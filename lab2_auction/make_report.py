# make_report.py - собирает REPORT.docx из REPORT.md (без внешних зависимостей,
# кроме python-docx). Поддерживает заголовки, таблицы, code-блоки и списки.
import os
import re

from docx import Document
from docx.enum.text import WD_ALIGN_PARAGRAPH
from docx.oxml import OxmlElement
from docx.oxml.ns import qn
from docx.shared import Cm, Pt, RGBColor


HERE = os.path.dirname(os.path.abspath(__file__))
SOURCE = os.path.join(HERE, "REPORT.md")
TARGET = os.path.join(HERE, "REPORT.docx")


def set_cell_shading(cell, color):
    properties = cell._tc.get_or_add_tcPr()
    shading = OxmlElement("w:shd")
    shading.set(qn("w:val"), "clear")
    shading.set(qn("w:color"), "auto")
    shading.set(qn("w:fill"), color)
    properties.append(shading)


def add_inline(paragraph, text, bold=False):
    # Разбирает **жирный** и `код` на отдельные run'ы.
    pattern = re.compile(r"(\*\*.+?\*\*|`.+?`)")
    for part in pattern.split(text):
        if not part:
            continue
        if part.startswith("**") and part.endswith("**") and len(part) > 4:
            run = paragraph.add_run(part[2:-2])
            run.bold = True
        elif part.startswith("`") and part.endswith("`") and len(part) > 2:
            run = paragraph.add_run(part[1:-1])
            run.font.name = "Consolas"
            run.font.size = Pt(9.5)
        else:
            run = paragraph.add_run(part)
            run.bold = bold


def add_code(document, lines):
    for line in lines:
        paragraph = document.add_paragraph()
        paragraph.paragraph_format.space_before = Pt(0)
        paragraph.paragraph_format.space_after = Pt(0)
        paragraph.paragraph_format.left_indent = Cm(0.7)
        run = paragraph.add_run(line if line else " ")
        run.font.name = "Consolas"
        run.font.size = Pt(9)
        run.font.color.rgb = RGBColor(0x1F, 0x1F, 0x1F)
    document.add_paragraph()


def add_table(document, rows):
    cells = [[cell.strip() for cell in row.strip().strip("|").split("|")] for row in rows]
    if len(cells) > 1 and all(re.fullmatch(r":?-{2,}:?", cell) for cell in cells[1]):
        cells.pop(1)
    if not cells:
        return
    columns = max(len(row) for row in cells)
    table = document.add_table(rows=0, cols=columns)
    table.style = "Table Grid"
    for index, row in enumerate(cells):
        table_row = table.add_row()
        for column in range(columns):
            text = row[column] if column < len(row) else ""
            paragraph = table_row.cells[column].paragraphs[0]
            add_inline(paragraph, text, bold=(index == 0))
            if index == 0:
                set_cell_shading(table_row.cells[column], "E8EEF7")
    document.add_paragraph()


def build():
    with open(SOURCE, encoding="utf-8") as handle:
        lines = handle.read().splitlines()

    document = Document()
    section = document.sections[0]
    section.left_margin = Cm(2.2)
    section.right_margin = Cm(1.5)
    section.top_margin = Cm(2.0)
    section.bottom_margin = Cm(2.0)

    style = document.styles["Normal"]
    style.font.name = "Times New Roman"
    style.font.size = Pt(12)
    style.element.rPr.rFonts.set(qn("w:eastAsia"), "Times New Roman")

    for level in range(1, 4):
        heading = document.styles[f"Heading {level}"]
        heading.font.name = "Times New Roman"
        heading.font.color.rgb = RGBColor(0x1F, 0x3B, 0x63)

    index = 0
    last_paragraph = None
    while index < len(lines):
        line = lines[index]

        if line.startswith("```"):
            index += 1
            code = []
            while index < len(lines) and not lines[index].startswith("```"):
                code.append(lines[index])
                index += 1
            index += 1
            add_code(document, code)
            last_paragraph = None
            continue

        if line.startswith("|"):
            rows = []
            while index < len(lines) and lines[index].startswith("|"):
                rows.append(lines[index])
                index += 1
            add_table(document, rows)
            last_paragraph = None
            continue

        # Продолжение предыдущего абзаца/пункта списка.
        if line.startswith("   ") and last_paragraph is not None:
            add_inline(last_paragraph, " " + line.strip())
            index += 1
            continue

        if line.startswith("### "):
            document.add_heading(line[4:], level=3)
            last_paragraph = None
        elif line.startswith("## "):
            document.add_heading(line[3:], level=2)
            last_paragraph = None
        elif line.startswith("# "):
            heading = document.add_heading(line[2:], level=1)
            heading.alignment = WD_ALIGN_PARAGRAPH.CENTER
            last_paragraph = None
        elif re.match(r"^\d+\.\s+", line):
            paragraph = document.add_paragraph()
            paragraph.paragraph_format.left_indent = Cm(0.6)
            add_inline(paragraph, line)
            last_paragraph = paragraph
        elif line.startswith("- "):
            paragraph = document.add_paragraph()
            paragraph.paragraph_format.left_indent = Cm(0.6)
            add_inline(paragraph, "• " + line[2:])
            last_paragraph = paragraph
        elif line.strip() == "---" or not line.strip():
            last_paragraph = None
        else:
            paragraph = document.add_paragraph()
            add_inline(paragraph, line)
            last_paragraph = paragraph
        index += 1

    document.save(TARGET)
    print("saved", TARGET)


if __name__ == "__main__":
    build()
