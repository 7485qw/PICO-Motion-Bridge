package io.picotrackers.motionbridge;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.pm.PermissionInfo;
import android.content.res.ColorStateList;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.text.InputType;
import android.view.View;
import android.widget.Button;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

public final class MainActivity extends Activity {
    private static final int PAPER = Color.rgb(241, 247, 245);
    private static final int INK = Color.rgb(23, 50, 45);
    private static final int SECONDARY = Color.rgb(55, 87, 80);
    private static final int TEAL = Color.rgb(15, 105, 96);
    private static final String SPATIAL = "com.picovr.permission.SPATIAL_DATA";
    private static final int SPATIAL_REQUEST = 49;
    private final Handler handler = new Handler(Looper.getMainLooper());
    private TextView headline, endpoint, metrics, codes;
    private Button start, stop, edit;
    private final Runnable update = new Runnable() {
        @Override public void run() {
            refresh();
            handler.postDelayed(this, 400);
        }
    };

    @Override protected void attachBaseContext(Context context) {
        super.attachBaseContext(AppLanguage.localize(context));
    }

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        getWindow().setStatusBarColor(PAPER);
        getWindow().setNavigationBarColor(PAPER);
        getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR);
        ScrollView scroller = new ScrollView(this);
        scroller.setFillViewport(true);
        scroller.setBackgroundColor(PAPER);
        LinearLayout layout = new LinearLayout(this);
        layout.setOrientation(LinearLayout.VERTICAL);
        layout.setPadding(dp(24), dp(22), dp(24), dp(18));
        scroller.addView(layout);
        setContentView(scroller);

        TextView title = label(getString(R.string.screen_title), 28, INK);
        title.setTypeface(null, Typeface.BOLD);
        add(layout, title, 0);
        add(layout, label(getString(R.string.start_hint), 15, SECONDARY), 5);

        LinearLayout panel = new LinearLayout(this);
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setPadding(dp(17), dp(15), dp(17), dp(15));
        GradientDrawable card = new GradientDrawable();
        card.setColor(Color.WHITE);
        card.setCornerRadius(dp(12));
        panel.setBackground(card);
        add(layout, panel, 17);
        headline = label("", 19, TEAL);
        headline.setTypeface(null, Typeface.BOLD);
        add(panel, headline, 0);
        endpoint = label("", 14, SECONDARY);
        add(panel, endpoint, 7);
        metrics = label("", 15, INK);
        metrics.setLineSpacing(dp(4), 1);
        add(panel, metrics, 10);
        codes = label("", 12, SECONDARY);
        add(panel, codes, 8);

        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        add(layout, row, 12);
        start = button(getString(R.string.start_forwarding), true);
        start.setOnClickListener(v -> requestStart());
        addButton(row, start, 0);
        stop = button(getString(R.string.stop_forwarding), false);
        stop.setOnClickListener(v -> {
            startService(new Intent(this, BridgeService.class).setAction(BridgeService.STOP));
            refresh();
        });
        addButton(row, stop, 8);
        LinearLayout options = new LinearLayout(this);
        options.setOrientation(LinearLayout.HORIZONTAL);
        add(layout, options, 6);
        edit = button(getString(R.string.edit_connection), false);
        edit.setOnClickListener(v -> editConnection());
        addButton(options, edit, 0);
        Button copy = button(getString(R.string.copy_diagnostics), false);
        copy.setOnClickListener(v -> {
            String report = headline.getText() + "\n" + endpoint.getText() + "\n" +
                    metrics.getText() + "\n" + codes.getText();
            getSystemService(ClipboardManager.class).setPrimaryClip(ClipData.newPlainText("Motion Bridge", report));
            Toast.makeText(this, R.string.diagnostics_copied, Toast.LENGTH_SHORT).show();
        });
        addButton(options, copy, 8);
        Button language = button("Language / 语言", false);
        language.setOnClickListener(v -> selectLanguage());
        add(layout, language, 6);
        add(layout, label(getString(R.string.calibration_hint), 13, SECONDARY), 12);
    }

    @Override protected void onResume() {
        super.onResume();
        handler.post(update);
    }

    @Override protected void onPause() {
        handler.removeCallbacks(update);
        super.onPause();
    }

    private void refresh() {
        BridgeService.Snapshot state = BridgeService.current;
        ComputerConnection connection = ComputerConnection.load(this);
        boolean active = BridgeService.active();
        headline.setText(state.headline());
        endpoint.setText(connection == null ? getString(R.string.connection_unset) :
                getString(R.string.connection_endpoint, connection.address, connection.port) +
                        (!active ? "" : "  ·  " + getString(state.pc ? R.string.pc_confirmed : R.string.pc_waiting)));
        String physical = state.physical < 0 ? getString(R.string.unknown) : Integer.toString(state.physical);
        metrics.setText(getString(R.string.metrics, physical, state.joints, state.objects,
                getString(state.head ? R.string.head_valid : R.string.head_waiting), state.hz, state.poseHz));
        codes.setText(state.stage < 0 ? "" : getString(R.string.diagnostic_codes, state.state, state.result, state.message));
        start.setEnabled(!active);
        stop.setEnabled(active);
        edit.setEnabled(!active);
    }

    private void requestStart() {
        if (ComputerConnection.load(this) == null) {
            editConnection();
            return;
        }
        try {
            PermissionInfo permission = getPackageManager().getPermissionInfo(SPATIAL, 0);
            if (permission.getProtection() == PermissionInfo.PROTECTION_DANGEROUS &&
                    checkSelfPermission(SPATIAL) != PackageManager.PERMISSION_GRANTED) {
                requestPermissions(new String[]{SPATIAL}, SPATIAL_REQUEST);
                return;
            }
        } catch (PackageManager.NameNotFoundException ignored) {
            // Some PICO runtimes do not register the permission with Android.
        }
        launchBridge();
    }

    @Override public void onRequestPermissionsResult(int request, String[] permissions, int[] results) {
        super.onRequestPermissionsResult(request, permissions, results);
        if (request != SPATIAL_REQUEST) return;
        if (results.length == 1 && results[0] == PackageManager.PERMISSION_GRANTED) launchBridge();
        else Toast.makeText(this, R.string.permission_required, Toast.LENGTH_LONG).show();
    }

    private void launchBridge() {
        startForegroundService(new Intent(this, BridgeService.class).setAction(BridgeService.START));
        refresh();
    }

    private void selectLanguage() {
        int current = AppLanguage.selection(this);
        new AlertDialog.Builder(this).setTitle("Language / 语言")
                .setSingleChoiceItems(new String[]{getString(R.string.system_language), "English", "简体中文"},
                        current, (dialog, choice) -> {
                            dialog.dismiss();
                            if (choice == current) return;
                            AppLanguage.save(this, choice);
                            recreate();
                        })
                .setNegativeButton(R.string.cancel, null).show();
    }

    private void editConnection() {
        ComputerConnection current = ComputerConnection.load(this);
        EditText address = new EditText(this);
        address.setId(View.generateViewId());
        address.setSingleLine(true);
        address.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_URI);
        address.setHint("192.168.1.100");
        if (current != null) address.setText(current.address);
        EditText port = new EditText(this);
        port.setId(View.generateViewId());
        port.setSingleLine(true);
        port.setInputType(InputType.TYPE_CLASS_NUMBER);
        port.setText(Integer.toString(current == null ? ComputerConnection.DEFAULT_PORT : current.port));
        TextView addressLabel = label(getString(R.string.pc_ipv4), 14, INK);
        addressLabel.setLabelFor(address.getId());
        TextView portLabel = label(getString(R.string.udp_port), 14, INK);
        portLabel.setLabelFor(port.getId());
        LinearLayout field = new LinearLayout(this);
        field.setOrientation(LinearLayout.VERTICAL);
        field.setPadding(dp(22), dp(14), dp(22), dp(8));
        add(field, label(getString(R.string.connection_instructions), 13, SECONDARY), 0);
        add(field, addressLabel, 12);
        add(field, address, 2);
        add(field, portLabel, 10);
        add(field, port, 2);
        ScrollView scroller = new ScrollView(this);
        scroller.addView(field);
        AlertDialog dialog = new AlertDialog.Builder(this).setTitle(R.string.edit_connection)
                .setView(scroller).setNegativeButton(R.string.cancel, null).setPositiveButton(R.string.save, null).create();
        dialog.setOnShowListener(ignored -> dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(v -> {
            String ip = address.getText().toString();
            if (!ComputerConnection.validAddress(ip)) {
                address.setError(getString(R.string.invalid_ip));
                address.requestFocus();
                return;
            }
            ComputerConnection connection = ComputerConnection.parse(ip, port.getText().toString());
            if (connection == null) {
                port.setError(getString(R.string.invalid_port));
                port.requestFocus();
                return;
            }
            connection.save(this);
            dialog.dismiss();
            refresh();
        }));
        dialog.show();
    }

    private int dp(int value) { return Math.round(value * getResources().getDisplayMetrics().density); }
    private TextView label(String text, int size, int color) {
        TextView view = new TextView(this);
        view.setText(text);
        view.setTextSize(size);
        view.setTextColor(color);
        view.setIncludeFontPadding(false);
        return view;
    }
    private void add(LinearLayout parent, View child, int margin) {
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(-1, -2);
        params.topMargin = dp(margin);
        parent.addView(child, params);
    }
    private Button button(String text, boolean filled) {
        Button view = new Button(this);
        view.setText(text);
        view.setAllCaps(false);
        view.setTextColor(filled ? Color.WHITE : INK);
        int[][] states = {{-android.R.attr.state_enabled}, {}};
        view.setBackgroundTintList(new ColorStateList(states, new int[]{
                Color.rgb(177, 190, 185), filled ? TEAL : Color.rgb(213, 232, 227)}));
        return view;
    }
    private void addButton(LinearLayout parent, View child, int margin) {
        child.setMinimumHeight(dp(49));
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(0, -2, 1);
        params.leftMargin = dp(margin);
        parent.addView(child, params);
    }
}
