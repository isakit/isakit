package main

import (
	"encoding/xml"
	"flag"
	"fmt"
	"io"
	"log"
	"os"
	"path/filepath"
	"sort"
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
	sysregDir := flag.String("sysreg", "", "path to SysReg XML directory (optional)")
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

	// Extract system registers if provided.
	if *sysregDir != "" {
		if err := extractSysRegs(*sysregDir, outDir, *jobs); err != nil {
			log.Fatalf("sysregs: %v", err)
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

	n, err := fmt.Fprintf(out, "// %s\n\n", instr.Title)
	if err != nil {
		return n, err
	}

	for _, enc := range instr.Encodings {
		if enc.Decode != "" {
			nn, _ := fmt.Fprintf(out, "%s\n\n", enc.Decode)
			n += nn
		}
	}

	if instr.PostDecode != "" {
		nn, _ := fmt.Fprintf(out, "%s\n\n", instr.PostDecode)
		n += nn
	}

	if instr.Execute != "" {
		nn, _ := fmt.Fprintf(out, "%s\n\n", instr.Execute)
		n += nn
	}

	return n, nil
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

func sanitizeName(name string) string {
	return strings.ReplaceAll(strings.ReplaceAll(name, "<", ""), ">", "")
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
}

// PseudocodeSection holds one extracted pseudocode section.
type PseudocodeSection struct {
	Name    string
	Section string
	Text    string
}

// parseInstruction parses an instruction XML file and extracts its pseudocode.
// Returns nil for aliases and non-instruction files.
func parseInstruction(r io.Reader) (*Instruction, error) {
	decoder := xml.NewDecoder(r)

	var instr Instruction
	var rootType string

	type state int
	const (
		stateNone state = iota
		statePstext
	)

	var cur state
	var curSection string
	var textBuf strings.Builder
	var depth int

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
			depth++
			switch t.Name.Local {
			case "instructionsection":
				for _, a := range t.Attr {
					switch a.Name.Local {
					case "id":
						instr.ID = a.Value
					case "title":
						instr.Title = a.Value
					case "type":
						rootType = a.Value
					}
				}
				if rootType != "instruction" {
					return nil, nil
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
			switch t.Name.Local {
			case "pstext":
				if cur == statePstext {
					text := strings.TrimSpace(textBuf.String())
					if text != "" {
						switch curSection {
						case "Decode":
							instr.Encodings = append(instr.Encodings, Encoding{
								Decode: text,
							})
						case "Execute":
							instr.Execute = text
						case "Postdecode":
							instr.PostDecode = text
						}
					}
					cur = stateNone
				}
			}
			depth--

		case xml.CharData:
			if cur == statePstext {
				textBuf.Write(t)
			}
		}
	}

	if instr.Execute == "" && len(instr.Encodings) == 0 {
		return nil, nil
	}

	return &instr, nil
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
				if current != nil {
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
