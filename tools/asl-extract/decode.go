package main

import (
	"encoding/xml"
	"fmt"
	"io"
	"log"
	"os"
	"path/filepath"
	"strconv"
	"strings"
	"sync"
)

// DiagramField represents one column in a decode regdiagram.
type DiagramField struct {
	Lo    int
	Width int
}

// Diagram represents a regdiagram's form and column fields.
type Diagram struct {
	Form   string
	Fields []DiagramField
}

// DecodeGroup is a branch node in the decode hierarchy.
type DecodeGroup struct {
	Label    string
	Diagram  Diagram
	Children []DecodeChild
}

// DecodeChild is one child within a group.
type DecodeChild struct {
	Patterns []string // one per parent diagram field: "'bits'", "!'bits'", or "_"
	IsGroup  bool
	Group    *DecodeGroup // non-nil if IsGroup
	Leaf     *DecodeLeaf  // non-nil if !IsGroup
}

// DecodeLeaf is a leaf node referencing an iclass.
type DecodeLeaf struct {
	Label       string
	Allocated   bool
	Predictable bool
}

// ITableField is a named field from an iclass_sect regdiagram.
type ITableField struct {
	Name  string
	HiBit int
	Width int
}

// ITableRow is one row in an instruction table.
type ITableRow struct {
	Patterns []string
	EncName  string
	Undef    bool
	Unpred   bool
	Nop      bool
}

// ITable holds a parsed instruction table for one iclass_sect.
type ITable struct {
	Fields  []ITableField
	Headers []string
	Rows    []ITableRow
}

// readDiagram reads a <regdiagram> element and returns its column fields.
func readDiagram(reg *xmlNode) Diagram {
	d := Diagram{Form: reg.attrs["form"]}
	for _, box := range reg.findAll("box") {
		hibit, _ := strconv.Atoi(box.attrs["hibit"])
		width := 1
		if w, ok := box.attrs["width"]; ok {
			width, _ = strconv.Atoi(w)
		}
		lo := hibit - width + 1
		d.Fields = append(d.Fields, DiagramField{Lo: lo, Width: width})
	}
	return d
}

// fieldToPattern converts XML constraint text to a pattern string.
func fieldToPattern(text string) string {
	text = strings.TrimSpace(text)
	if text == "" {
		return "-"
	}
	if strings.HasPrefix(text, "!= ") {
		return "!{'" + text[3:] + "'}"
	}
	return "'" + text + "'"
}

// readDecode reads a <decode> element and returns patterns aligned to the
// parent diagram columns.
func readDecode(d *xmlNode, columns []DiagramField) []string {
	values := make(map[int]string)
	for _, box := range d.findAll("box") {
		hibit, _ := strconv.Atoi(box.attrs["hibit"])
		width := 1
		if w, ok := box.attrs["width"]; ok {
			width, _ = strconv.Atoi(w)
		}
		lo := hibit - width + 1
		c := box.find("c")
		text := ""
		if c != nil {
			text = c.iterText()
		}
		values[lo] = fieldToPattern(text)
	}
	result := make([]string, len(columns))
	for i, col := range columns {
		if pat, ok := values[col.Lo]; ok {
			result[i] = pat
		} else {
			result[i] = "-"
		}
	}
	return result
}

// readIClass reads a leaf <node> with an iclass attribute.
func readIClass(n *xmlNode) *DecodeLeaf {
	return &DecodeLeaf{
		Label:       n.attrs["iclass"],
		Allocated:   n.attrs["unallocated"] != "1",
		Predictable: n.attrs["unpredictable"] != "1",
	}
}

// readGroup recursively builds a DecodeGroup from a hierarchy element.
func readGroup(label string, g *xmlNode) *DecodeGroup {
	rd := g.find("regdiagram")
	if rd == nil {
		return &DecodeGroup{Label: label}
	}
	diagram := readDiagram(rd)

	group := &DecodeGroup{
		Label:   label,
		Diagram: diagram,
	}

	for _, n := range g.findAll("node") {
		dec := readDecode(n.find("decode"), diagram.Fields)
		child := DecodeChild{Patterns: dec}

		if _, ok := n.attrs["iclass"]; ok {
			child.IsGroup = false
			child.Leaf = readIClass(n)
		} else if gname, ok := n.attrs["groupname"]; ok {
			child.IsGroup = true
			child.Group = readGroup(gname, n)
		}

		group.Children = append(group.Children, child)
	}

	return group
}

// patchFieldName renames reserved words used as field names.
func patchFieldName(name string) string {
	if name == "type" {
		return "type1"
	}
	return name
}

// readITables reads all <iclass_sect> elements from the encoding index root.
func readITables(root *xmlNode) map[string]*ITable {
	classes := make(map[string]*ITable)

	// iclass_sect elements appear as direct children of the root.
	for _, sect := range root.findAll("iclass_sect") {
		id := sect.attrs["id"]
		table := &ITable{}

		// Extract fields from regdiagram (only named boxes).
		if rd := sect.find("regdiagram"); rd != nil {
			for _, box := range rd.findAll("box") {
				name := box.attrs["name"]
				if name == "" {
					continue
				}
				hibit, _ := strconv.Atoi(box.attrs["hibit"])
				width := 1
				if w, ok := box.attrs["width"]; ok {
					width, _ = strconv.Atoi(w)
				}
				table.Fields = append(table.Fields, ITableField{
					Name:  patchFieldName(name),
					HiBit: hibit,
					Width: width,
				})
			}
		}

		// Extract instruction table.
		it := sect.find("instructiontable")
		if it == nil {
			classes[id] = table
			continue
		}

		// Headers from <thead>.
		thead := it.find("thead")
		if thead != nil {
			for _, tr := range thead.findAll("tr") {
				for _, th := range tr.findAll("th") {
					if th.attrs["class"] == "bitfields" {
						table.Headers = append(table.Headers, patchFieldName(strings.TrimSpace(th.iterText())))
					}
				}
			}
		}

		// Rows from <tbody>.
		tbody := it.find("tbody")
		if tbody != nil {
			for _, tr := range tbody.findAll("tr") {
				row := ITableRow{
					EncName: tr.attrs["encname"],
					Undef:   tr.attrs["undef"] == "1",
					Unpred:  tr.attrs["unpred"] == "1",
					Nop:     tr.attrs["reserved_nop_hint"] == "1",
				}
				for _, td := range tr.findAll("td") {
					if td.attrs["class"] == "bitfield" {
						row.Patterns = append(row.Patterns, fieldToPattern(td.iterText()))
					}
				}
				table.Rows = append(table.Rows, row)
			}
		}

		classes[id] = table
	}

	return classes
}

// parseEncodingNames parses one instruction XML file and returns a map
// from encoding name to instr_* function name.
func parseEncodingNames(r io.Reader) (map[string]string, error) {
	decoder := xml.NewDecoder(r)
	root, err := buildTree(decoder)
	if err != nil {
		return nil, err
	}
	if root == nil || root.tag != "instructionsection" {
		return nil, nil
	}
	if root.attrs["type"] != "instruction" {
		return nil, nil
	}

	instrID := root.attrs["id"]
	result := make(map[string]string)

	classes := root.find("classes")
	if classes == nil {
		return result, nil
	}

	iclasses := classes.findAll("iclass")
	for _, iclass := range iclasses {
		iclassID := iclass.attrs["id"]

		var funcName string
		if len(iclasses) > 1 {
			funcName = "instr_" + instrID + "_" + iclassID
		} else {
			funcName = "instr_" + instrID
		}

		for _, enc := range iclass.findAll("encoding") {
			if name, ok := enc.attrs["name"]; ok {
				result[name] = funcName
			}
		}
	}

	return result, nil
}

// buildEncNameMap builds a global encoding name -> function name map
// by parsing all instruction XML files concurrently.
func buildEncNameMap(files []string, jobs int) (map[string]string, error) {
	type result struct {
		m   map[string]string
		err error
	}

	sem := make(chan struct{}, jobs)
	results := make(chan result, len(files))
	var wg sync.WaitGroup

	for _, path := range files {
		wg.Add(1)
		go func(p string) {
			defer wg.Done()
			sem <- struct{}{}
			defer func() { <-sem }()

			f, err := os.Open(p)
			if err != nil {
				results <- result{err: err}
				return
			}
			defer f.Close()

			m, err := parseEncodingNames(f)
			results <- result{m: m, err: err}
		}(path)
	}

	go func() {
		wg.Wait()
		close(results)
	}()

	global := make(map[string]string)
	for res := range results {
		if res.err != nil {
			log.Printf("warning: encoding names: %v", res.err)
			continue
		}
		for k, v := range res.m {
			global[k] = v
		}
	}

	return global, nil
}

// sliceExpr returns an ASL v1 bit slice expression for an instruction field.
func sliceExpr(lo, width int) string {
	if width == 1 {
		return fmt.Sprintf("instruction[%d]", lo)
	}
	hi := lo + width - 1
	return fmt.Sprintf("instruction[%d:%d]", hi, lo)
}

// indent returns a string of spaces for the given indentation level.
func indent(level int) string {
	return strings.Repeat("    ", level)
}

// writeDecodeTree writes a complete ASL v1 decode function.
func writeDecodeTree(w io.Writer, group *DecodeGroup, classes map[string]*ITable, encMap map[string]string) {
	fmt.Fprintf(w, "// Auto-generated A64 decode tree.\n\n")
	fmt.Fprintf(w, "func decode_%s(instruction: bits(32))\nbegin\n", group.Label)
	writeGroup(w, group, classes, encMap, 1)
	fmt.Fprintf(w, "end;\n")
}

// writeGroup recursively emits a case statement for a decode group.
func writeGroup(w io.Writer, group *DecodeGroup, classes map[string]*ITable, encMap map[string]string, level int) {
	ind := indent(level)

	// Build case expression from diagram fields.
	var slices []string
	for _, f := range group.Diagram.Fields {
		slices = append(slices, sliceExpr(f.Lo, f.Width))
	}

	fmt.Fprintf(w, "%s// %s\n", ind, group.Label)
	caseExpr := strings.Join(slices, ", ")
	if len(slices) > 1 {
		caseExpr = "(" + caseExpr + ")"
	}
	fmt.Fprintf(w, "%scase %s of\n", ind, caseExpr)

	for _, child := range group.Children {
		pats := strings.Join(child.Patterns, ", ")
		whenPat := pats
		if len(child.Patterns) > 1 {
			whenPat = "(" + pats + ")"
		}

		if child.IsGroup {
			fmt.Fprintf(w, "%s    when %s =>\n", ind, whenPat)
			writeGroup(w, child.Group, classes, encMap, level+2)
		} else {
			leaf := child.Leaf
			if leaf.Allocated && leaf.Predictable {
				fmt.Fprintf(w, "%s    when %s =>\n", ind, whenPat)
				writeITable(w, leaf.Label, classes, encMap, level+2)
			} else if !leaf.Allocated {
				fmt.Fprintf(w, "%s    when %s => UNDEFINED(); // %s\n", ind, whenPat, leaf.Label)
			} else {
				fmt.Fprintf(w, "%s    when %s => UNPREDICTABLE(); // %s\n", ind, whenPat, leaf.Label)
			}
		}
	}

	fmt.Fprintf(w, "%send;\n", ind)
}

// writeITable emits a case statement for an instruction class table.
func writeITable(w io.Writer, iclassID string, classes map[string]*ITable, encMap map[string]string, level int) {
	ind := indent(level)
	table, ok := classes[iclassID]
	if !ok {
		fmt.Fprintf(w, "%s// unknown iclass: %s\n", ind, iclassID)
		return
	}

	fmt.Fprintf(w, "%s// %s\n", ind, iclassID)

	// No headers: single encoding, emit direct call.
	if len(table.Headers) == 0 {
		if len(table.Rows) == 1 {
			row := table.Rows[0]
			writeRowAction(w, row, encMap, level)
		}
		return
	}

	// Build case expression from header fields.
	fieldMap := make(map[string]ITableField)
	for _, f := range table.Fields {
		fieldMap[f.Name] = f
	}

	var slices []string
	for _, hdr := range table.Headers {
		if f, ok := fieldMap[hdr]; ok {
			slices = append(slices, sliceExpr(f.HiBit-f.Width+1, f.Width))
		} else {
			slices = append(slices, hdr) // fallback: use name directly
		}
	}

	caseExpr := strings.Join(slices, ", ")
	if len(slices) > 1 {
		caseExpr = "(" + caseExpr + ")"
	}
	fmt.Fprintf(w, "%scase %s of\n", ind, caseExpr)

	for _, row := range table.Rows {
		pats := strings.Join(row.Patterns, ", ")
		whenPat := pats
		if len(row.Patterns) > 1 {
			whenPat = "(" + pats + ")"
		}
		if row.Undef {
			fmt.Fprintf(w, "%s    when %s => UNDEFINED();\n", ind, whenPat)
		} else if row.Unpred {
			fmt.Fprintf(w, "%s    when %s => UNPREDICTABLE();\n", ind, whenPat)
		} else if row.Nop {
			fmt.Fprintf(w, "%s    when %s => NOP();\n", ind, whenPat)
		} else {
			funcName := encMap[row.EncName]
			if funcName == "" {
				fmt.Fprintf(w, "%s    when %s => // unresolved: %s\n", ind, whenPat, row.EncName)
			} else {
				fmt.Fprintf(w, "%s    when %s => %s(instruction);\n", ind, whenPat, funcName)
			}
		}
	}

	fmt.Fprintf(w, "%send;\n", ind)
}

// writeRowAction emits the action for a single instruction table row
// (used when the table has no decode headers).
func writeRowAction(w io.Writer, row ITableRow, encMap map[string]string, level int) {
	ind := indent(level)
	if row.Undef {
		fmt.Fprintf(w, "%sUNDEFINED();\n", ind)
	} else if row.Unpred {
		fmt.Fprintf(w, "%sUNPREDICTABLE();\n", ind)
	} else if row.Nop {
		fmt.Fprintf(w, "%sNOP();\n", ind)
	} else {
		funcName := encMap[row.EncName]
		if funcName == "" {
			fmt.Fprintf(w, "%s// unresolved: %s\n", ind, row.EncName)
		} else {
			fmt.Fprintf(w, "%s%s(instruction);\n", ind, funcName)
		}
	}
}

// extractDecodeTree parses encodingindex.xml and writes decode.asl.
func extractDecodeTree(xmlPath, outDir string, encMap map[string]string) error {
	f, err := os.Open(xmlPath)
	if err != nil {
		return err
	}
	defer f.Close()

	decoder := xml.NewDecoder(f)
	root, err := buildTree(decoder)
	if err != nil {
		return fmt.Errorf("parsing %s: %w", xmlPath, err)
	}

	if root == nil {
		return fmt.Errorf("empty encoding index: %s", xmlPath)
	}

	iset := root.attrs["instructionset"]

	hierarchy := root.find("hierarchy")
	if hierarchy == nil {
		return fmt.Errorf("no <hierarchy> in %s", xmlPath)
	}

	group := readGroup(iset, hierarchy)
	classes := readITables(root)

	outPath := filepath.Join(outDir, "decode.asl")
	out, err := os.Create(outPath)
	if err != nil {
		return err
	}
	defer out.Close()

	writeDecodeTree(out, group, classes, encMap)

	log.Printf("extracted decode tree (%d iclasses) -> %s", len(classes), outPath)
	return nil
}
