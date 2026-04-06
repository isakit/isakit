// RUN: %aslkit --parse %s
constant msg = "Something with \\ backslashes.";
func main () => integer begin println(msg); return 0; end;
