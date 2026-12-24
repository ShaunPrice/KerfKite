package au.cncstudio.pocket;

import android.app.AlertDialog;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.os.Looper;
import android.widget.EditText;
import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Collections;
import java.util.List;
import java.util.Locale;

/**
 * Runs the drawing screen itself on a private folder, with stand-ins for the parts of Android it uses. Run by
 * validation/pocket_logic_check.py.
 */
public final class WorkshopActivityCheck {
    /** The drawing screen of an app that has just been installed. */
    private static final class Workshop extends Screen {
        Workshop() throws Exception { super(fresh()); }

        private static WorkshopActivity fresh() throws Exception {
            Context.files = Files.createTempDirectory("pocket").toFile();
            Context.forget();
            return new WorkshopActivity();
        }
        /** Adds a shape with what is typed for its width and height. */
        void add(String width, String height) throws Exception {
            Looper.run(() -> {
                button("Add shape").tap();
                List<EditText> fields = find(dialog().view, EditText.class);
                fields.get(0).type(width);
                fields.get(2).type(height); // X stands below the width
                dialog().getButton(-1).tap();
                return null;
            });
        }
        void open(String document) throws Exception {
            File file = new File(Context.files, "document.json");
            Files.write(file.toPath(), document.getBytes(StandardCharsets.UTF_8));
            Looper.run(() -> { activity.result(41, android.app.Activity.RESULT_OK, new Intent().setData(new Uri(file.getPath()))); return null; });
            until(() -> !AlertDialog.SHOWN.isEmpty(), 5000, "the document was read");
        }
    }

    /** Where a comma is the decimal separator the number pad may offer nothing else: 12,5 is twelve and a half. */
    private static void decimalComma() throws Exception {
        Locale before = Locale.getDefault();
        try {
            Locale.setDefault(Locale.GERMANY);
            Workshop screen = new Workshop();
            screen.add("12,5", "7.25");
            Screen.check(Looper.run(() -> screen.says("Rectangle · 12.5 × 7.3 mm")), "12,5 was not read as twelve and a half");
            screen.leave();
            Locale.setDefault(Locale.UK);
            Workshop other = new Workshop();
            other.add("1,000", "10"); // a comma between the thousands is still left out
            Screen.check(!Looper.run(() -> other.says("Rectangle · 1.0 × ")), "1,000 was read as one");
            other.leave();
        } finally {
            Locale.setDefault(before);
        }
    }

    /** Two quick taps on Delete ask twice; both answers are about the shape that was selected. */
    private static void deletingOneShape() throws Exception {
        Workshop screen = new Workshop();
        screen.add("50", "20");
        screen.add("30", "10");
        Looper.run(() -> {
            screen.button("Delete").tap();
            screen.button("Delete").tap();
            Screen.dialog().getButton(-1).tap();
            Screen.dialog().getButton(-1).tap();
            return null;
        });
        Screen.check(Looper.run(() -> screen.says("Rectangle · 50.0 × 20.0 mm")), "the shape that was not chosen went too");
        screen.leave();
    }

    /** A project can be deleted while another one in the library cannot be read. */
    private static void deletingBesideADamagedProject() throws Exception {
        Workshop screen = new Workshop();
        for (File file : new File(Context.files, "projects").listFiles()) Files.write(file.toPath(), new byte[]{'{'});
        Looper.run(() -> {
            screen.button("My projects").tap();
            Screen.button(Screen.dialog().view, "New project").tap();
            Screen.dialog().getButton(-1).tap(); // it is named Untitled (2)
            screen.button("My projects").tap();
            Screen.button(Screen.dialog().view, "Delete current").tap();
            Screen.dialog().getButton(-1).tap();
            return null;
        });
        Screen.check(AlertDialog.SHOWN.isEmpty() && !Looper.run(() -> screen.says("Untitled (2)")), "the project could not be deleted");
        screen.leave();
    }

    /** A project that cannot be opened can be deleted, and does not come back. */
    private static void deletingADamagedProject() throws Exception {
        Workshop screen = new Workshop();
        File damaged = new File(Context.files, "projects").listFiles()[0];
        Files.write(damaged.toPath(), new byte[]{'{'});
        screen.leave();
        Screen again = new Screen(new WorkshopActivity());
        for (int answer : new int[]{-2, -1}) {
            Looper.run(() -> {
                again.button("My projects").tap();
                Screen.button(Screen.dialog().view, "Untitled").tap();
                return null;
            });
            Screen.check(String.valueOf(Screen.dialog().title).contains("“Untitled” could not be opened"), "a damaged project was opened");
            Looper.run(() -> { Screen.dialog().getButton(answer).tap(); return null; });
            Screen.check(damaged.exists() == (answer == -2) && AlertDialog.SHOWN.isEmpty(), "Keep keeps the damaged project and Delete deletes it");
        }
        again.leave();
        Screen last = new Screen(new WorkshopActivity());
        Screen.check(Looper.run(() -> last.says("Untitled") && !last.says("could not be opened")), "the next start still looks for the deleted project");
        last.leave();
    }

    /** A name the workstation allows does not keep its project out: it is cut, as the web editor cuts it. */
    private static void longNames() throws Exception {
        for (String name : new String[]{"\"" + String.join("", Collections.nCopies(5, "Sign for the workshop door ")) + "\"", "\"Two\\nlines\"", "null"}) {
            Workshop screen = new Workshop();
            screen.open("{\"format\":\"pi-cnc-studio/1\",\"metadata\":{\"name\":" + name + "},\"settings\":{\"width\":100,\"height\":50,\"mode\":\"laser\"},"
                    + "\"objects\":[{\"name\":\"a\",\"paths\":[[[0,0],[9,9]]]}]}");
            Screen.check(String.valueOf(Screen.dialog().title).startsWith("Open “"), "refused for its name: " + Screen.dialog().message);
            Screen.check(!name.equals("null") || String.valueOf(Screen.dialog().title).contains("Imported project"), "a project without a name was called null");
            screen.leave();
        }
    }

    public static void main(String[] args) throws Exception {
        Screen.run("drawing screen checks", WorkshopActivityCheck::decimalComma, WorkshopActivityCheck::deletingOneShape,
                WorkshopActivityCheck::deletingBesideADamagedProject, WorkshopActivityCheck::deletingADamagedProject, WorkshopActivityCheck::longNames);
    }
}
