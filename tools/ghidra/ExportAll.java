//Exports functions, decompiled C and strings-with-xrefs for the V-Chat decomp workbench.
//@category VChat
import ghidra.app.script.GhidraScript;
import ghidra.app.decompiler.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import java.io.*;

public class ExportAll extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        File dir = new File(args.length > 0 ? args[0] : "/tmp");
        dir.mkdirs();
        String base = currentProgram.getName();
        FunctionManager fm = currentProgram.getFunctionManager();
        try (PrintWriter fw = new PrintWriter(new FileWriter(new File(dir, base + ".functions.csv")))) {
            fw.println("address,name,size,calling_convention,is_thunk,callers,callees,signature");
            for (Function f : fm.getFunctions(true)) {
                String sig = f.getPrototypeString(false, false).replace("\"", "'");
                fw.printf("0x%s,%s,%d,%s,%s,%d,%d,\"%s\"%n", f.getEntryPoint(), f.getName(true),
                    f.getBody().getNumAddresses(), f.getCallingConventionName(), f.isThunk(),
                    f.getCallingFunctions(monitor).size(), f.getCalledFunctions(monitor).size(), sig);
            }
        }
        try (PrintWriter sw = new PrintWriter(new FileWriter(new File(dir, base + ".strings.tsv")))) {
            ReferenceManager rm = currentProgram.getReferenceManager();
            DataIterator it = currentProgram.getListing().getDefinedData(true);
            while (it.hasNext()) {
                Data d = it.next();
                if (!d.hasStringValue()) continue;
                String val = String.valueOf(d.getValue()).replace("\t", " ").replace("\n", "\\n").replace("\r", "\\r");
                StringBuilder refs = new StringBuilder();
                for (Reference ref : rm.getReferencesTo(d.getAddress())) {
                    Function f = getFunctionContaining(ref.getFromAddress());
                    refs.append(f == null ? "?" : f.getName(true)).append('@').append(ref.getFromAddress()).append(' ');
                }
                sw.println(d.getAddress() + "\t" + val + "\t" + refs.toString().trim());
            }
        }
        DecompInterface di = new DecompInterface();
        di.openProgram(currentProgram);
        int ok = 0, fail = 0;
        try (PrintWriter cw = new PrintWriter(new FileWriter(new File(dir, base + ".decomp.c")))) {
            for (Function f : fm.getFunctions(true)) {
                if (f.isThunk() || f.isExternal()) continue;
                if (monitor.isCancelled()) break;
                DecompileResults r = di.decompileFunction(f, 60, monitor);
                cw.println("// ==== " + f.getEntryPoint() + " " + f.getName(true));
                if (r != null && r.decompileCompleted()) { cw.println(r.getDecompiledFunction().getC()); ok++; }
                else { cw.println("// decompile failed: " + (r == null ? "null" : r.getErrorMessage())); fail++; }
            }
        }
        di.dispose();
        println("EXPORTALL " + base + " decompiled=" + ok + " failed=" + fail);
    }
}
