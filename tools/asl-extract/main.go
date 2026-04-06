package main

import (
	"encoding/json"
	"encoding/xml"
	"flag"
	"fmt"
	"io"
	"log"
	"os"
	"path/filepath"
	"sort"
	"strconv"
	"strings"
	"sync"
)

func main() {
	log.SetFlags(0)

	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: asl-extract [flags] <isa-xml-dir> <output-dir>\n\n")
		fmt.Fprintf(os.Stderr, "Extracts ASL1 pseudocode from Arm ISA XML spec files.\n\n")
		fmt.Fprintf(os.Stderr, "Flags:\n")
		flag.PrintDefaults()
	}

	jobs := flag.Int("j", 8, "number of parallel workers")
	sysregDir := flag.String("sysreg", "", "path to SysReg XML directory")
	featuresJSON := flag.String("features", "", "path to Features.json file")
	flag.Parse()

	if flag.NArg() != 2 {
		flag.Usage()
		os.Exit(1)
	}

	isaDir := flag.Arg(0)
	outDir := flag.Arg(1)

	if err := os.MkdirAll(outDir, 0o755); err != nil {
		log.Fatal(err)
	}

	// Extract shared pseudocode.
	sharedPath := filepath.Join(isaDir, "shared_pseudocode.xml")
	if err := extractSharedPseudocode(sharedPath, outDir); err != nil {
		log.Fatalf("shared pseudocode: %v", err)
	}

	// Extract instruction semantics.
	xmlFiles, err := filepath.Glob(filepath.Join(isaDir, "*.xml"))
	if err != nil {
		log.Fatal(err)
	}

	var instrFiles []string
	for _, f := range xmlFiles {
		if filepath.Base(f) == "shared_pseudocode.xml" {
			continue
		}
		instrFiles = append(instrFiles, f)
	}

	if err := extractInstructions(instrFiles, outDir, *jobs); err != nil {
		log.Fatalf("instructions: %v", err)
	}

	// Build encoding name -> function name map and extract decode tree.
	encMap, err := buildEncNameMap(instrFiles, *jobs)
	if err != nil {
		log.Fatalf("encoding map: %v", err)
	}
	encIndexPath := filepath.Join(isaDir, "encodingindex.xml")
	if err := extractDecodeTree(encIndexPath, outDir, encMap); err != nil {
		log.Fatalf("decode tree: %v", err)
	}

	// Extract system registers if provided.
	if *sysregDir != "" {
		if err := extractSysRegs(*sysregDir, outDir, *jobs); err != nil {
			log.Fatalf("sysregs: %v", err)
		}
	}

	// Extract features if provided.
	if *featuresJSON != "" {
		if err := extractFeatures(*featuresJSON, outDir); err != nil {
			log.Fatalf("features: %v", err)
		}
	}
}

// extractSharedPseudocode extracts all pseudocode sections from
// shared_pseudocode.xml into a single shared_pseudocode.asl file.
func extractSharedPseudocode(xmlPath, outDir string) error {
	f, err := os.Open(xmlPath)
	if err != nil {
		return err
	}
	defer f.Close()

	sections, err := parsePseudocodeSections(f)
	if err != nil {
		return fmt.Errorf("parsing %s: %w", xmlPath, err)
	}

	outPath := filepath.Join(outDir, "shared_pseudocode.asl")
	out, err := os.Create(outPath)
	if err != nil {
		return err
	}
	defer out.Close()

	for _, s := range sections {
		fmt.Fprintf(out, "%s\n\n", s.Text)
	}

	log.Printf("extracted %d shared pseudocode sections -> %s", len(sections), outPath)
	return nil
}

// extractInstructions extracts decode+execute pseudocode from each instruction
// XML file. Each instruction becomes a file under outDir/instructions/.
func extractInstructions(files []string, outDir string, jobs int) error {
	instrDir := filepath.Join(outDir, "instructions")
	if err := os.MkdirAll(instrDir, 0o755); err != nil {
		return err
	}

	sem := make(chan struct{}, jobs)
	var wg sync.WaitGroup
	var mu sync.Mutex
	var extracted, skipped int

	for _, xmlFile := range files {
		wg.Add(1)
		go func(path string) {
			defer wg.Done()
			sem <- struct{}{}
			defer func() { <-sem }()

			n, err := extractOneInstruction(path, instrDir)

			mu.Lock()
			defer mu.Unlock()
			if err != nil {
				log.Printf("warning: %s: %v", filepath.Base(path), err)
				skipped++
			} else if n == 0 {
				skipped++
			} else {
				extracted++
			}
		}(xmlFile)
	}

	wg.Wait()
	log.Printf("extracted %d instructions, skipped %d -> %s", extracted, skipped, instrDir)
	return nil
}

// extractOneInstruction processes a single instruction XML file and writes
// its ASL pseudocode. Returns the number of bytes written (0 if skipped).
func extractOneInstruction(xmlPath, instrDir string) (int, error) {
	f, err := os.Open(xmlPath)
	if err != nil {
		return 0, err
	}
	defer f.Close()

	instr, err := parseInstruction(f)
	if err != nil {
		return 0, err
	}
	if instr == nil {
		return 0, nil // alias or non-instruction, skip
	}

	outPath := filepath.Join(instrDir, instr.ID+".asl")
	out, err := os.Create(outPath)
	if err != nil {
		return 0, err
	}
	defer out.Close()

	var sb strings.Builder
	fmt.Fprintf(&sb, "// %s\n\n", instr.Title)

	for _, enc := range instr.Encodings {
		funcName := "instr_" + enc.Name
		fmt.Fprintf(&sb, "func %s (instruction: bits(32))\nbegin\n", funcName)

		// Bit unpacking from regdiagram (matches bundler.py asl_for_instruction_fields)
		fieldPositions := instrFieldPositions(enc.Fields)
		for _, fp := range fieldPositions {
			fmt.Fprintf(&sb, "    let %s = instruction[%s];\n", fp.name, fp.pos)
		}

		if len(fieldPositions) > 0 {
			sb.WriteString("\n")
		}

		// Decode
		if enc.Decode != "" {
			writeIndented(&sb, enc.Decode)
			sb.WriteString("\n")
		}

		// Postdecode
		if instr.PostDecode != "" {
			writeIndented(&sb, instr.PostDecode)
			sb.WriteString("\n")
		}

		// Execute
		if instr.Execute != "" {
			writeIndented(&sb, instr.Execute)
			sb.WriteString("\n")
		}

		sb.WriteString("end;\n\n")
	}

	n, err := out.WriteString(sb.String())
	return n, err
}

// extractSysRegs extracts system register type definitions from SysReg XML files.
func extractSysRegs(sysregDir, outDir string, jobs int) error {
	xmlFiles, err := filepath.Glob(filepath.Join(sysregDir, "*.xml"))
	if err != nil {
		return err
	}

	type regResult struct {
		path string
		regs []Register
		err  error
	}

	results := make(chan regResult, len(xmlFiles))
	sem := make(chan struct{}, jobs)
	var wg sync.WaitGroup

	for _, xmlFile := range xmlFiles {
		wg.Add(1)
		go func(path string) {
			defer wg.Done()
			sem <- struct{}{}
			defer func() { <-sem }()

			f, err := os.Open(path)
			if err != nil {
				results <- regResult{path: path, err: err}
				return
			}
			defer f.Close()

			regs, err := parseRegisterFile(f)
			results <- regResult{path: path, regs: regs, err: err}
		}(xmlFile)
	}

	go func() {
		wg.Wait()
		close(results)
	}()

	var allRegs []Register
	var extracted, skipped int
	seen := make(map[string]bool)

	for res := range results {
		if res.err != nil {
			log.Printf("warning: sysreg %s: %v", filepath.Base(res.path), res.err)
			skipped++
			continue
		}
		for _, reg := range res.regs {
			// Skip implementation-defined registers (matches bundler.py)
			if strings.HasPrefix(reg.LongName, "IMPLEMENTATION DEFINED") {
				continue
			}
			if seen[reg.Name] {
				continue
			}
			seen[reg.Name] = true
			allRegs = append(allRegs, reg)
			extracted++
		}
	}

	// Sort for deterministic output.
	sort.Slice(allRegs, func(i, j int) bool {
		return allRegs[i].Name < allRegs[j].Name
	})

	outPath := filepath.Join(outDir, "sysregs.asl")
	out, err := os.Create(outPath)
	if err != nil {
		return err
	}
	defer out.Close()

	for _, reg := range allRegs {
		fmt.Fprintf(out, "// %s (%s)\n", reg.LongName, reg.Name)
		fmt.Fprintf(out, "%s\n", reg.TypeDecl())
		fmt.Fprintf(out, "%s\n", reg.VarDecl())
		fmt.Fprintf(out, "%s\n\n", reg.AccessorDecl())
	}

	log.Printf("extracted %d system registers, skipped %d -> %s", extracted, skipped, outPath)
	return nil
}

// extractFeatures generates a Feature enumeration type from Arm's Features.json.
// Matches herdtools7 build_features.py.
func extractFeatures(jsonPath, outDir string) error {
	data, err := os.ReadFile(jsonPath)
	if err != nil {
		return err
	}

	var obj struct {
		Parameters []struct {
			Name string `json:"name"`
		} `json:"parameters"`
	}
	if err := json.Unmarshal(data, &obj); err != nil {
		return fmt.Errorf("parsing %s: %w", jsonPath, err)
	}

	var names []string
	for _, p := range obj.Parameters {
		if strings.HasPrefix(p.Name, "FEAT") {
			names = append(names, p.Name)
		}
	}
	sort.Strings(names)

	outPath := filepath.Join(outDir, "features.asl")
	out, err := os.Create(outPath)
	if err != nil {
		return err
	}
	defer out.Close()

	fmt.Fprintf(out, "type Feature of enumeration {\n")
	for _, name := range names {
		fmt.Fprintf(out, "  %s,\n", name)
	}
	fmt.Fprintf(out, "};\n")

	log.Printf("extracted %d features -> %s", len(names), outPath)
	return nil
}

// Register holds an extracted system register definition.
type Register struct {
	Name     string
	LongName string
	Length   int
	Fields   []RegField
}

// RegField holds one bitfield of a system register.
type RegField struct {
	Name string
	MSB  int
	LSB  int
}

// TypeDecl returns the ASL type declaration for this register.
func (r Register) TypeDecl() string {
	typeName := sanitizeName(r.Name) + "_Type"
	if len(r.Fields) == 0 {
		return fmt.Sprintf("type %s of bits(%d);", typeName, r.Length)
	}

	var sb strings.Builder
	fmt.Fprintf(&sb, "type %s of bits(%d) {\n", typeName, r.Length)
	for _, f := range r.Fields {
		if f.MSB == f.LSB {
			fmt.Fprintf(&sb, "  [%d] %s,\n", f.MSB, f.Name)
		} else {
			fmt.Fprintf(&sb, "  [%d:%d] %s,\n", f.MSB, f.LSB, f.Name)
		}
	}
	sb.WriteString("};")
	return sb.String()
}

// VarDecl returns the ASL variable declaration for this register.
func (r Register) VarDecl() string {
	typeName := sanitizeName(r.Name) + "_Type"
	varName := "_" + sanitizeName(r.Name)
	return fmt.Sprintf("var %s: %s;", varName, typeName)
}

// AccessorDecl returns the ASL accessor declaration for this register.
func (r Register) AccessorDecl() string {
	typeName := sanitizeName(r.Name) + "_Type"
	regName := sanitizeName(r.Name)
	varName := "_" + regName
	return fmt.Sprintf(`accessor %s() <=> v: %s
begin
  readonly getter
    return %s;
  end;

  setter
    %s = v;
  end;
end;`, regName, typeName, varName, varName)
}

type fieldPos struct {
	name string
	pos  string
}

// instrFieldPositions computes field positions from regdiagram boxes,
// matching the logic in bundler.py asl_for_instruction_fields.
// Handles split fields (e.g., name<4:1> appearing in multiple boxes).
func instrFieldPositions(fields []InstrField) []fieldPos {
	type entry struct {
		name string
		pos  string       // for simple fields
		parts []struct {  // for split fields
			sliceHi, sliceLo int
			pos              string
		}
	}

	// Ordered unique field names
	var order []string
	entries := make(map[string]*entry)

	for _, f := range fields {
		name := strings.TrimSpace(f.Name)

		var pos string
		if f.Width == 1 {
			pos = strconv.Itoa(f.HiBit)
		} else {
			pos = fmt.Sprintf("%d : ((%d - %d) + 1)", f.HiBit, f.HiBit, f.Width)
		}

		// Check for slice syntax: name<hi:lo> or name<n>
		if idx := strings.IndexByte(name, '<'); idx >= 0 {
			baseName := name[:idx]
			slicePart := name[idx+1 : len(name)-1] // strip < >

			e, ok := entries[baseName]
			if !ok {
				e = &entry{name: baseName}
				entries[baseName] = e
				order = append(order, baseName)
			}

			// Convert existing simple entry to split
			if e.pos != "" {
				e.parts = append(e.parts, struct {
					sliceHi, sliceLo int
					pos              string
				}{0, 0, e.pos})
				e.pos = ""
			}

			var shi, slo int
			if parts := strings.SplitN(slicePart, ":", 2); len(parts) == 2 {
				shi, _ = strconv.Atoi(parts[0])
				slo, _ = strconv.Atoi(parts[1])
			} else {
				shi, _ = strconv.Atoi(slicePart)
				slo = shi
			}
			e.parts = append(e.parts, struct {
				sliceHi, sliceLo int
				pos              string
			}{shi, slo, pos})
			continue
		}

		// Simple identifier
		if _, ok := entries[name]; ok {
			// Duplicate: convert to split field
			e := entries[name]
			if e.pos != "" {
				e.parts = append(e.parts, struct {
					sliceHi, sliceLo int
					pos              string
				}{0, 0, e.pos})
				e.pos = ""
			}
			wStr := strconv.Itoa(f.Width)
			e.parts = append(e.parts, struct {
				sliceHi, sliceLo int
				pos              string
			}{0, 0, wStr + ":0"})
			continue
		}

		entries[name] = &entry{name: name, pos: pos}
		order = append(order, name)
	}

	// Build result
	var result []fieldPos
	for _, name := range order {
		e := entries[name]
		if e.pos != "" {
			result = append(result, fieldPos{name: name, pos: e.pos})
		} else if len(e.parts) > 0 {
			// Sort by slice hi descending
			sort.Slice(e.parts, func(i, j int) bool {
				return e.parts[i].sliceHi > e.parts[j].sliceHi
			})
			var positions []string
			for _, p := range e.parts {
				positions = append(positions, p.pos)
			}
			result = append(result, fieldPos{name: name, pos: strings.Join(positions, ", ")})
		}
	}
	return result
}

func writeIndented(sb *strings.Builder, text string) {
	for _, line := range strings.Split(text, "\n") {
		sb.WriteString("    ")
		sb.WriteString(line)
		sb.WriteString("\n")
	}
}

// sanitizeName matches herdtools7 bundler.py sanitise_to_asl_name:
// strip <...> array templates, then replace spaces with underscores.
func sanitizeName(name string) string {
	// Strip <...> substrings (RE_VARIABLE_ARRAY in bundler.py)
	for {
		start := strings.IndexByte(name, '<')
		if start < 0 {
			break
		}
		end := strings.IndexByte(name[start:], '>')
		if end < 0 {
			break
		}
		name = name[:start] + name[start+end+1:]
	}
	name = strings.ReplaceAll(name, " ", "_")
	return name
}

// Instruction holds the extracted pseudocode for one instruction.
type Instruction struct {
	ID         string
	Title      string
	Encodings  []Encoding
	PostDecode string
	Execute    string
}

// Encoding holds the decode pseudocode for one encoding variant.
type Encoding struct {
	Name   string
	Decode string
	Fields []InstrField // bit fields from regdiagram
}

// InstrField is a named field extracted from a regdiagram box.
type InstrField struct {
	Name  string
	HiBit int
	Width int
}

// PseudocodeSection holds one extracted pseudocode section.
type PseudocodeSection struct {
	Name    string
	Section string
	Text    string
}

// xmlNode is a simple tree representation for instruction XML parsing.
// Content is stored as an ordered list of parts: either text strings or
// child element nodes, preserving document order.
type xmlNode struct {
	tag   string
	attrs map[string]string
	parts []any // string or *xmlNode, in document order
}

func (n *xmlNode) children() []*xmlNode {
	var result []*xmlNode
	for _, p := range n.parts {
		if c, ok := p.(*xmlNode); ok {
			result = append(result, c)
		}
	}
	return result
}

func buildTree(decoder *xml.Decoder) (*xmlNode, error) {
	var stack []*xmlNode
	var root *xmlNode

	for {
		tok, err := decoder.Token()
		if err == io.EOF {
			break
		}
		if err != nil {
			return nil, err
		}

		switch t := tok.(type) {
		case xml.StartElement:
			node := &xmlNode{
				tag:   t.Name.Local,
				attrs: make(map[string]string),
			}
			for _, a := range t.Attr {
				node.attrs[a.Name.Local] = a.Value
			}
			if len(stack) > 0 {
				stack[len(stack)-1].parts = append(stack[len(stack)-1].parts, node)
			} else {
				root = node
			}
			stack = append(stack, node)

		case xml.EndElement:
			stack = stack[:len(stack)-1]

		case xml.CharData:
			if len(stack) > 0 {
				stack[len(stack)-1].parts = append(stack[len(stack)-1].parts, string(t))
			}
		}
	}
	return root, nil
}

func (n *xmlNode) find(tag string) *xmlNode {
	for _, p := range n.parts {
		if c, ok := p.(*xmlNode); ok && c.tag == tag {
			return c
		}
	}
	return nil
}

func (n *xmlNode) findAll(tag string) []*xmlNode {
	var result []*xmlNode
	for _, p := range n.parts {
		if c, ok := p.(*xmlNode); ok && c.tag == tag {
			result = append(result, c)
		}
	}
	return result
}

// iterText collects all text content from a node and its descendants
// in document order, skipping element tags (like <a> links in the XML).
func (n *xmlNode) iterText() string {
	var sb strings.Builder
	n.collectText(&sb)
	return sb.String()
}

func (n *xmlNode) collectText(sb *strings.Builder) {
	for _, p := range n.parts {
		switch v := p.(type) {
		case string:
			sb.WriteString(v)
		case *xmlNode:
			v.collectText(sb)
		}
	}
}

// parseInstruction parses an instruction XML file and extracts its pseudocode.
// Returns nil for aliases and non-instruction files.
func parseInstruction(r io.Reader) (*Instruction, error) {
	decoder := xml.NewDecoder(r)
	root, err := buildTree(decoder)
	if err != nil {
		return nil, err
	}
	if root == nil || root.tag != "instructionsection" {
		return nil, nil
	}

	rootType := root.attrs["type"]
	if rootType != "instruction" {
		return nil, nil
	}

	instr := &Instruction{
		ID:    root.attrs["id"],
		Title: root.attrs["title"],
	}

	// Extract execute and postdecode from top-level ps_section
	for _, psSection := range root.findAll("ps_section") {
		for _, ps := range psSection.findAll("ps") {
			for _, pstext := range ps.findAll("pstext") {
				section := pstext.attrs["section"]
				text := strings.TrimSpace(pstext.iterText())
				if text == "" {
					continue
				}
				switch section {
				case "Execute":
					instr.Execute = text
				case "Postdecode":
					instr.PostDecode = text
				}
			}
		}
	}

	// Extract per-encoding-class decode and regdiagram fields
	classes := root.find("classes")
	if classes != nil {
		iclasses := classes.findAll("iclass")
		for _, iclass := range iclasses {
			enc := Encoding{}

			iclassID := iclass.attrs["id"]
			if len(iclasses) > 1 {
				enc.Name = instr.ID + "_" + iclassID
			} else {
				enc.Name = instr.ID
			}

			// Extract fields from regdiagram
			if rd := iclass.find("regdiagram"); rd != nil {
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
					enc.Fields = append(enc.Fields, InstrField{
						Name:  name,
						HiBit: hibit,
						Width: width,
					})
				}
			}

			// Extract decode pseudocode
			if psSection := iclass.find("ps_section"); psSection != nil {
				if ps := psSection.find("ps"); ps != nil {
					for _, pstext := range ps.findAll("pstext") {
						if pstext.attrs["section"] == "Decode" {
							text := strings.TrimSpace(pstext.iterText())
							if text != "" {
								enc.Decode = text
							}
						}
					}
				}
			}

			instr.Encodings = append(instr.Encodings, enc)
		}
	}

	if instr.Execute == "" && len(instr.Encodings) == 0 {
		return nil, nil
	}

	return instr, nil
}

// parsePseudocodeSections extracts all pseudocode sections from a
// shared_pseudocode.xml file.
func parsePseudocodeSections(r io.Reader) ([]PseudocodeSection, error) {
	decoder := xml.NewDecoder(r)

	var sections []PseudocodeSection

	type state int
	const (
		stateNone state = iota
		statePstext
	)

	var cur state
	var curName, curSection string
	var textBuf strings.Builder

	for {
		tok, err := decoder.Token()
		if err == io.EOF {
			break
		}
		if err != nil {
			return nil, err
		}

		switch t := tok.(type) {
		case xml.StartElement:
			switch t.Name.Local {
			case "ps":
				for _, a := range t.Attr {
					if a.Name.Local == "name" {
						curName = a.Value
					}
				}
			case "pstext":
				cur = statePstext
				textBuf.Reset()
				for _, a := range t.Attr {
					if a.Name.Local == "section" {
						curSection = a.Value
					}
				}
			}

		case xml.EndElement:
			if t.Name.Local == "pstext" && cur == statePstext {
				text := strings.TrimSpace(textBuf.String())
				if text != "" {
					sections = append(sections, PseudocodeSection{
						Name:    curName,
						Section: curSection,
						Text:    text,
					})
				}
				cur = stateNone
			}

		case xml.CharData:
			if cur == statePstext {
				textBuf.Write(t)
			}
		}
	}

	return sections, nil
}

// parseRegisterFile parses a SysReg XML file and extracts register definitions.
func parseRegisterFile(r io.Reader) ([]Register, error) {
	decoder := xml.NewDecoder(r)

	var regs []Register
	var current *Register
	var currentField *RegField
	var inText string // which element's text we're collecting
	var textBuf strings.Builder

	for {
		tok, err := decoder.Token()
		if err == io.EOF {
			break
		}
		if err != nil {
			return nil, err
		}

		switch t := tok.(type) {
		case xml.StartElement:
			switch t.Name.Local {
			case "register":
				reg := Register{Length: 64} // default
				for _, a := range t.Attr {
					if a.Name.Local == "is_register" && a.Value != "True" {
						reg.Length = -1 // mark as not-a-register
					}
				}
				current = &reg

			case "reg_short_name":
				if current != nil {
					inText = "reg_short_name"
					textBuf.Reset()
				}

			case "reg_long_name":
				if current != nil {
					inText = "reg_long_name"
					textBuf.Reset()
				}

			case "fields":
				if current != nil && current.Length > 0 {
					for _, a := range t.Attr {
						if a.Name.Local == "length" {
							fmt.Sscanf(a.Value, "%d", &current.Length)
						}
					}
				}

			case "field":
				if current != nil {
					currentField = &RegField{}
				}

			case "field_name":
				if currentField != nil {
					inText = "field_name"
					textBuf.Reset()
				}

			case "field_msb":
				if currentField != nil {
					inText = "field_msb"
					textBuf.Reset()
				}

			case "field_lsb":
				if currentField != nil {
					inText = "field_lsb"
					textBuf.Reset()
				}
			}

		case xml.EndElement:
			switch t.Name.Local {
			case "register":
				if current != nil && current.Length > 0 && current.Name != "" {
					// Deduplicate fields: keep the first occurrence of each name.
					seen := make(map[string]bool)
					var deduped []RegField
					for _, f := range current.Fields {
						if !seen[f.Name] {
							seen[f.Name] = true
							deduped = append(deduped, f)
						}
					}
					current.Fields = deduped
					regs = append(regs, *current)
				}
				current = nil

			case "reg_short_name":
				if inText == "reg_short_name" && current != nil {
					current.Name = strings.TrimSpace(textBuf.String())
					inText = ""
				}

			case "reg_long_name":
				if inText == "reg_long_name" && current != nil {
					current.LongName = strings.TrimSpace(textBuf.String())
					inText = ""
				}

			case "field":
				if currentField != nil && current != nil && currentField.Name != "" {
					current.Fields = append(current.Fields, *currentField)
				}
				currentField = nil

			case "field_name":
				if inText == "field_name" && currentField != nil {
					name := strings.TrimSpace(textBuf.String())
					if name != "IMPLEMENTATION DEFINED" {
						currentField.Name = name
					}
					inText = ""
				}

			case "field_msb":
				if inText == "field_msb" && currentField != nil {
					fmt.Sscanf(strings.TrimSpace(textBuf.String()), "%d", &currentField.MSB)
					inText = ""
				}

			case "field_lsb":
				if inText == "field_lsb" && currentField != nil {
					fmt.Sscanf(strings.TrimSpace(textBuf.String()), "%d", &currentField.LSB)
					inText = ""
				}
			}

		case xml.CharData:
			if inText != "" {
				textBuf.Write(t)
			}
		}
	}

	return regs, nil
}
